// SPDX-License-Identifier: GPL-3.0-or-later
#include "mqtt.h"
#include "app_config.h"
#include "automode.h"
#include "board.h"
#include "fan.h"
#include "ha_discovery.h"
#include "fan_logic.h"
#include "settings.h"
#include "src/webui/ota.h"
#include "src/webui/restarts.h"
#include <ESP8266WiFi.h>
#include <PubSubClient.h>
#include <coredecls.h>   // can_yield()

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

namespace mqtt {

using settings::S;

static WiFiClient wifiClient;
static PubSubClient client(wifiClient);
static char hostBuf[80];
static bool configured = false;
static bool ever = false;
static uint32_t lastAttempt = 0;
static uint32_t lastStatus = 0;
static int lastRc = 0;
static bool up = false;                 // connected, as of the last loop() (safe to read from anywhere)
static volatile bool wantReconnect = false, wantAnnounce = false;
static uint32_t connectedAt = 0;
static const uint32_t CATCH_UP_MS = 5000;
static String liveId, liveBase;         // the ID and <prefix>/<id> this connection was made with
static int power = 0;
static const uint32_t RETRY_MS = 5000;
static const uint32_t STATUS_MS = 2000;

static const char WILL_PAYLOAD[] = "Not connected!";

// <prefix>/<id>/<sub> in a static buffer (use it before the next call)
static const char *topic(const char *sub) {
  static char t[112];
  snprintf(t, sizeof t, "%s/%s/%s", S.prefix.c_str(), S.id.c_str(), sub);
  return t;
}

// The web pages' requests run inside the network code, where nothing may wait for the network:
// what they publish waits here for loop().
struct Waiting { char sub[24], payload[12]; };
static Waiting waiting[16];
static uint8_t nWaiting = 0;

void pub(const char *sub, const char *payload) {
  if (!can_yield()) {
    if (!up) return;
    if (nWaiting < sizeof waiting / sizeof waiting[0]) {
      strlcpy(waiting[nWaiting].sub, sub, sizeof waiting[0].sub);
      strlcpy(waiting[nWaiting].payload, payload, sizeof waiting[0].payload);
      nWaiting++;
    }
    return;
  }
  if (!client.connected()) return;
  client.publish(topic(sub), payload, true);
  Serial.printf("\r\nMqtt out [%s] >%s<", topic(sub), payload);
}

bool connected() { return up; }
bool everConnected() { return ever; }
bool catchingUp() { return up && millis() - connectedAt < CATCH_UP_MS; }
void announce() { wantAnnounce = true; }

// power: the mean of the last 6 readings, as Node-RED did it
static int powers[6];
static uint8_t nPowers = 0, atPower = 0;
void setPowerReading(int a0) {
  power = a0;
  powers[atPower] = a0;
  atPower = (atPower + 1) % 6;
  if (nPowers < 6) nPowers++;
}
float kw() {
  if (S.kwDiv <= 0 || !nPowers) return 0;
  float s = 0;
  for (uint8_t i = 0; i < nPowers; i++) s += powers[i];
  const float v = (s / nPowers - S.kwZero) / S.kwDiv;
  return v > 0 ? v : 0;
}
int powerReading() { return power; }

const char *stateText() {
  if (up) return "Connected";
  if (!S.host.length()) return "No broker set";
  if (WiFi.status() != WL_CONNECTED) return "Waiting for Wi-Fi";
  switch (lastRc) {
    case 0:                            return "Connecting";
    case MQTT_CONNECT_BAD_CREDENTIALS:
    case MQTT_CONNECT_UNAUTHORIZED:    return S.pw.length() ? "Broker refused the user or password" : "Broker refused the login: no password saved";
    case MQTT_CONNECT_BAD_CLIENT_ID:   return "Broker refused the client ID";
    case MQTT_CONNECT_UNAVAILABLE:     return "Broker is not available";
    case MQTT_CONNECTION_TIMEOUT:      return "Broker didn't answer";
    default:                           return "Can't reach the broker";
  }
}

static void pubTimeText(char *out, size_t n, uint32_t ms) {
  const uint32_t s = ms / 1000;
  snprintf(out, n, "%04u:%02u:%02u:%02u", (unsigned)(s / 86400), (unsigned)(s / 3600 % 24), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
}

static void pubStatus() {
  char msg[100], up[20];
  const fan::State st = fan::state();
  pubTimeText(up, sizeof up, millis());
  snprintf(msg, sizeof msg, "RSSI: %d\r\n0-1Delay: %u\r\n%s", (int)WiFi.RSSI(), (unsigned)st.waitS, up);
  pub("msg/msg", msg);
  char a[8]; itoa(power, a, 10);
  pub("state/power", a);
  if (S.kwDiv > 0) { char k[12]; dtostrf(kw(), 1, 1, k); pub("state/kw", k); }
  static uint8_t slow = 0;
  if (slow++ % 15 == 0) { itoa(WiFi.RSSI(), a, 10); pub("state/rssi", a); }      // every 30 s
}

static void pubAllState() {
  String id = WiFi.localIP().toString();
  id += "\r\nMAC: " + WiFi.macAddress().substring(9);
  id += "\r\nID: " + String(ESP.getChipId());
  pub("msg/id", id.c_str());
  automode::publishState();
  fan::publishState();            // what the fan is doing now; the commands come from the broker's retained ones
}

// what follows "<prefix>/" + word + "/" in the topic, or null
static const char *after(const char *t, const char *word) {
  const size_t pl = S.prefix.length();
  if (strncmp(t, S.prefix.c_str(), pl) != 0 || t[pl] != '/') return nullptr;
  t += pl + 1;
  const size_t wl = strlen(word);
  if (strncmp(t, word, wl) != 0 || t[wl] != '/') return nullptr;
  return t + wl + 1;
}

static float number(const byte *p, unsigned int len) {
  char b[16];
  if (len > sizeof b - 1) len = sizeof b - 1;
  memcpy(b, p, len); b[len] = 0;
  return atof(b);
}

static void onMessage(char *t, byte *payload, unsigned int len) {
  Serial.printf("\r\nMqtt in [%s] >", t);
  Serial.write(payload, len);
  Serial.print("<");
  if (len == 0) return;
  const int v = fanlogic::payloadNumber(payload, len);

  const bool isTemp = S.tempTopic == t, isHum = S.humTopic == t;
  if (isTemp || isHum) {
    if (isdigit(payload[0]) || payload[0] == '-') (isTemp ? automode::outdoorTemp : automode::outdoorHumidity)(number(payload, len));
    return;
  }

  // allfans: copy the command to this fan's own topic (retained), which then applies it
  const char *rest = after(t, "allfans");
  if (rest) {
    char dst[112], num[8];
    snprintf(dst, sizeof dst, "%s/%s/%s", S.prefix.c_str(), S.id.c_str(), rest);
    if (!strncmp(rest, "cmd2/", 5)) {                    // as it came: a trigger can be -2.5
      const unsigned int n = len < sizeof num - 1 ? len : sizeof num - 1;
      memcpy(num, payload, n); num[n] = 0;
    } else itoa(v, num, 10);
    client.publish(dst, num, true);
    Serial.printf("\r\nMqtt out [%s] >%s<", dst, num);
    return;
  }

  rest = after(t, S.id.c_str());
  if (!rest) return;
  // Just after connecting these are what the broker kept, not someone's hand.
  const bool byHand = !catchingUp();
  if (!strcmp(rest, "cmd/run")) {
    const int run = payload[0] == '0' ? 0 : payload[0] == '1' ? 1 : 2;
    if (byHand) automode::runByHand(run);
    fan::cmdRun(run);
  }
  else if (!strcmp(rest, "cmd/speed")) {
    if (byHand) automode::speedByHand(constrain(v, 0, 100));
    fan::cmdSpeed(v);
  }
  else if (!strcmp(rest, "cmd/reboot")) {                // never one the broker kept: that would go on for ever
    if (byHand && payload[0] == '1') { restarts::because("Asked over MQTT"); ota::scheduleRestart(500); }
  }
  else if (!strncmp(rest, "cmd2/", 5)) {
    char what[24];
    strlcpy(what, rest + 5, sizeof what);                // rest is in the buffer that publishing uses
    automode::set(what, number(payload, len));
  }
  else if (!strcmp(rest, "cmd/pwmtype")) fan::cmdPwmType(payload[0] == '0' ? 0 : 1);
  else if (!strcmp(rest, "cmd/pwmmax"))  fan::cmdPwmMax(v);
  else if (!strcmp(rest, "cmd/pwm"))     fan::cmdPwm(v);
  else if (!strcmp(rest, "cmd/ondelay")) fan::cmdOnDelay(v);
}

static void connectNow() {
  char willTopic[112], sub[112];
  snprintf(willTopic, sizeof willTopic, "%s/%s/msg/msg", S.prefix.c_str(), S.id.c_str());
  Serial.printf("\r\nMQTT: connecting to %s:%u as %s ...", S.host.c_str(), (unsigned)S.port, S.id.c_str());
  // Copies: a page may save new settings while this waits for the broker.
  const String id = S.id, user = S.user, pw = S.pw;
  const bool auth = user.length() > 0;
  if (client.connect(id.c_str(), auth ? user.c_str() : nullptr, auth ? pw.c_str() : nullptr, willTopic, 1, true, WILL_PAYLOAD)) {
    Serial.print("connected");
    lastRc = 0; ever = true;
    snprintf(sub, sizeof sub, "%s/%s/cmd/#", S.prefix.c_str(), S.id.c_str());
    client.subscribe(sub, 1);
    snprintf(sub, sizeof sub, "%s/allfans/cmd/#", S.prefix.c_str());
    client.subscribe(sub, 1);
    snprintf(sub, sizeof sub, "%s/allfans/cmd2/#", S.prefix.c_str());
    client.subscribe(sub, 1);
    snprintf(sub, sizeof sub, "%s/%s/cmd2/#", S.prefix.c_str(), S.id.c_str());
    client.subscribe(sub, 1);
    if (S.tempTopic.length()) client.subscribe(S.tempTopic.c_str());
    if (S.humTopic.length()) client.subscribe(S.humTopic.c_str());
    connectedAt = millis();
    up = true;
    liveId = id;
    liveBase = S.prefix + "/" + id;
    wantAnnounce = true;
    pubAllState();
    lastStatus = millis();
  } else {
    lastRc = client.state() ? client.state() : -1;
    Serial.printf("failed, rc=%d, retry in %u s", lastRc, (unsigned)(RETRY_MS / 1000));
  }
}

// ---- Home Assistant ----
struct Counter : Print {                                  // how long the message will be
  size_t n = 0;
  size_t write(uint8_t) override { n++; return 1; }
  size_t write(const uint8_t *, size_t k) override { n += k; return k; }
};
struct Sender : Print {                                   // to the broker, 128 bytes at a time
  uint8_t b[128]; size_t n = 0;
  size_t write(uint8_t c) override { b[n++] = c; if (n == sizeof b) flush(); return 1; }
  size_t write(const uint8_t *p, size_t k) override { for (size_t i = 0; i < k; i++) write(p[i]); return k; }
  void flush() override { if (n) client.write(b, n); n = 0; }
};
static String haTopic(const String &id) { return "homeassistant/device/farmfan_" + id + "/config"; }

// Any message written by `write`, retained, straight to the broker.
template <class W> static size_t publishWritten(const String &t, W write) {
  Counter c;
  write(c);
  if (!client.beginPublish(t.c_str(), c.n, true)) return 0;
  Sender s;
  write(s);
  s.flush();
  return client.endPublish() ? c.n : 0;
}

static void sendAnnouncement() {
  wantAnnounce = false;
  if (!S.ha) { client.publish(haTopic(liveId).c_str(), (const uint8_t *)"", 0, true); return; }   // empty: remove it
  const String ip = WiFi.localIP().toString();
  const ha::Info i = {liveBase.c_str(), liveId.c_str(), ip.c_str(), BOARD_NAME, FW_VERSION, FAN_HAS_SPEED != 0, S.kwDiv > 0};
  const size_t n = publishWritten(haTopic(liveId), [&i](Print &o) { ha::write(o, i); });
  const String prefix = liveBase.substring(0, liveBase.length() - liveId.length() - 1);
  publishWritten(haTopic("allfans"), [&prefix](Print &o) { ha::writeAll(o, prefix.c_str()); });
  Serial.printf("\r\nHome Assistant: announced as %s (%u bytes)", liveId.c_str(), (unsigned)n);
}

void begin() {
  wifiClient.setTimeout(3000);         // ms on this core: a dead broker never holds loop() long
  client.setSocketTimeout(3);
  client.setKeepAlive(15);
  client.setCallback(onMessage);
  reconnect();
}

void reconnect() { wantReconnect = true; }            // may come from a page: loop() does it

static void applySettings() {
  wantReconnect = false;
  if (client.connected()) {
    if (liveBase != S.prefix + "/" + S.id) {              // renamed: take the old name away
      client.publish(haTopic(liveId).c_str(), (const uint8_t *)"", 0, true);
      client.publish((liveBase + "/msg/msg").c_str(), WILL_PAYLOAD, true);
    }
    client.disconnect();
  }
  strlcpy(hostBuf, S.host.c_str(), sizeof hostBuf);   // PubSubClient keeps the pointer
  client.setServer(hostBuf, S.port);
  configured = S.host.length() > 0;
  lastRc = 0;
  lastAttempt = millis() - RETRY_MS;                  // try right away
}

void loop() {
  if (wantReconnect) applySettings();
  up = client.connected();
  if (up) {
    client.loop();
    if (wantAnnounce && !catchingUp()) sendAnnouncement();   // after the kept commands are in
    if (nWaiting) {
      Waiting w[sizeof waiting / sizeof waiting[0]];
      const uint8_t n = nWaiting;
      memcpy(w, waiting, sizeof(Waiting) * n);
      nWaiting = 0;
      for (uint8_t i = 0; i < n; i++) pub(w[i].sub, w[i].payload);
    }
    if (millis() - lastStatus >= STATUS_MS) { lastStatus = millis(); pubStatus(); }
    return;
  }
  nWaiting = 0;
  // Not connected: the outputs are left exactly as they are.
  if (!configured || WiFi.status() != WL_CONNECTED) return;
  if (millis() - lastAttempt < RETRY_MS) return;
  lastAttempt = millis();
  connectNow();
  up = client.connected();
}

}  // namespace mqtt
