// SPDX-License-Identifier: GPL-3.0-or-later
#include "mqtt.h"
#include "app_config.h"
#include "automode.h"
#include "board.h"
#include "fan.h"
#include "fan_logic.h"
#include "ha_discovery.h"
#include "settings.h"
#include "web.h"
#include "src/webui/devlog.h"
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
static uint32_t ownerNoted = 0;
static uint32_t downSince = 0;          // not connected since (0 = connected)
static int lastRc = 0;
static bool up = false;                 // connected, as of the last loop() (safe to read from anywhere)
static volatile bool wantReconnect = false;
static bool wantAnnounce = false;       // tell Home Assistant what this fan is
static uint32_t connectedAt = 0;
static const uint32_t CATCH_UP_MS = 5000;
static volatile bool wantNamePub = false;   // the page set the name: tell the broker (retained)
static int power = 0;
static const uint32_t RETRY_MS = 5000;
static const uint32_t STATUS_MS = 2000;

static const char WILL_PAYLOAD[] = "Not connected!";

static void logf(const char *fmt, ...) {
  char buf[96];
  va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
  devlog::add("mqtt", buf);
}

// <prefix>/<name>/<sub> in a static buffer (use it before the next call). The name is the
// friendly one, or the device ID until it has one.
static const char *topic(const char *sub) {
  static char t[112];
  snprintf(t, sizeof t, "%s/%s/%s", S.prefix.c_str(), settings::topicName(), sub);
  return t;
}
// <prefix>/dev/<3b02>/<sub>: this unit's own topics, whatever its name.
static const char *devTopic(const char *sub) {
  static char t[80];
  snprintf(t, sizeof t, "%s/dev/%s/%s", S.prefix.c_str(), settings::mac4(), sub);
  return t;
}

// The web page's requests run inside the network code, where nothing may wait for the network:
// what they publish waits here for loop().
struct Waiting { char sub[24], payload[12]; };
static Waiting waiting[12];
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
uint32_t downFor() { return up || !downSince ? 0 : millis() - downSince; }
bool catchingUp() { return up && millis() - connectedAt < CATCH_UP_MS; }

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

// The fan settings that come over config/..., as one retained JSON.
void pubConfig() {
  if (!can_yield() || !client.connected()) return;
  char j[200], div[12];
  dtostrf(S.kwDiv, 1, 2, div);
  snprintf(j, sizeof j, "{\"rpin\":%u,\"rhigh\":%u,\"ppin\":%u,\"phigh\":%u,\"pwmtype\":%u,\"pwmmax\":%u,"
                        "\"ondelay\":%u,\"resume\":%u,\"after\":%u,\"kwzero\":%u,\"kwdiv\":%s,\"ha\":%u}",
           S.relayPin, S.relayHigh, S.pwmPin, S.pwmHigh, S.pwmType, S.pwmMax, S.onDelay, S.resume, S.resumeAfter, S.kwZero, div, S.ha);
  client.publish(topic("state/config"), j, true);
}

// Who this unit is, retained under its own ID, so a new one shows up by itself.
static void pubInfo() {
  char j[200];
  snprintf(j, sizeof j, "{\"id\":\"%s\",\"name\":\"%s\",\"ip\":\"%s\",\"fw\":\"" FW_VERSION "\",\"topics\":\"%s/%s\"}",
           settings::deviceId(), S.name.c_str(), WiFi.localIP().toString().c_str(), S.prefix.c_str(), settings::topicName());
  client.publish(devTopic("info"), j, true);
  // With a name: say which unit has it, to catch two given the same one.
  if (S.name.length()) client.publish(topic("owner"), settings::mac4(), true);
}

void pubWebState(bool on) { pub("state/webui", on ? "1" : "0"); }

static void pubAllState() {
  String id = WiFi.localIP().toString();
  id += "\r\nMAC: " + WiFi.macAddress().substring(9);
  // The end of the MAC, as in the hotspot's name (FanCtl-3B02) and the device ID (fan-3b02).
  id += "\r\nID: " + String(settings::mac4());
  pub("msg/id", id.c_str());
  pubInfo();
  pubConfig();
  pubWebState(web::on());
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

// A retained name for this unit (dev/<3b02>/name): saved, then the topics move to it.
static void onName(const byte *payload, unsigned int len) {
  char n[32] = "";
  if (len >= sizeof n) { logf("name refused: longer than 23 characters"); return; }
  memcpy(n, payload, len); n[len] = 0;
  String name = n; name.trim();
  if (name == settings::deviceId()) name = "";          // its own ID: no separate name
  if (name == S.name) return;
  if (!settings::setName(name)) { logf("name \"%s\" refused: letters, numbers, - and _ only", n); return; }
  if (name.length()) logf("name is now \"%s\": topics %s/%s/...", name.c_str(), S.prefix.c_str(), name.c_str());
  else logf("name cleared: topics %s/%s/...", S.prefix.c_str(), settings::deviceId());
  reconnect();                                          // subscribe and announce under the new name
}

static float number(const byte *p, unsigned int len) {
  char b[16];
  if (len > sizeof b - 1) len = sizeof b - 1;
  memcpy(b, p, len); b[len] = 0;
  return atof(b);
}

// config/<key>: the fan settings over MQTT (retained), checked like the page's.
static void onConfig(const char *key, const byte *payload, unsigned int len) {
  const int v = fanlogic::payloadNumber(payload, len);
  const bool on = payload[0] == '1';
  if (!strcmp(key, "ondelay"))      { fan::cmdOnDelay(v); pubConfig(); return; }
  if (!strcmp(key, "pwmtype"))      { fan::cmdPwmType(on ? 1 : 0); pubConfig(); return; }
  if (!strcmp(key, "pwmmax"))       { fan::cmdPwmMax(v); pubConfig(); return; }
  if (!strcmp(key, "resume"))       { if (S.resume != on) { S.resume = on; settings::save(); } pubConfig(); return; }
  if (!strcmp(key, "after")) {
    if (v < 10 || v > 3600) { logf("config/after refused: 10 to 3600 s"); return; }
    if (S.resumeAfter != v) { S.resumeAfter = v; settings::save(); }
    pubConfig(); return;
  }
  if (!strcmp(key, "ha"))           { if (S.ha != on) { S.ha = on; settings::save(); } wantAnnounce = true; pubConfig(); return; }
  if (!strcmp(key, "kwzero"))       { if (v <= 1023 && S.kwZero != v) { S.kwZero = v; settings::save(); } pubConfig(); return; }
  if (!strcmp(key, "kwdiv")) {
    const float d = number(payload, len);
    if (d < 0 || d > 10000) { logf("config/kwdiv refused: 0 to 10000"); return; }
    if ((d > 0) != (S.kwDiv > 0)) wantAnnounce = true;     // the kW reading comes or goes
    if (S.kwDiv != d) { S.kwDiv = d; settings::save(); }
    pubConfig(); return;
  }
  if (!strcmp(key, "temptopic") || !strcmp(key, "humtopic")) {
    if (len > 80) { logf("config/%s refused: up to 80 characters", key); return; }
    String n; n.reserve(len);
    for (unsigned int i = 0; i < len; i++) n += (char)payload[i];
    n.trim();
    if (n.indexOf('+') >= 0 || n.indexOf('#') >= 0) { logf("config/%s refused: one topic, no wildcards", key); return; }
    String &cur = key[0] == 't' ? S.tempTopic : S.humTopic;
    if (cur == n) return;
    cur = n;
    settings::save();
    reconnect();
    return;
  }
  // Pins: a change restarts the controller (the outputs are set up once, at start-up).
  uint8_t rp = S.relayPin, pp = S.pwmPin; bool rh = S.relayHigh, ph = S.pwmHigh;
  if (!strcmp(key, "rpin")) rp = v;
  else if (!strcmp(key, "ppin")) pp = v;
  else if (!strcmp(key, "rhigh")) rh = on;
  else if (!strcmp(key, "phigh")) ph = on;
  else { logf("config/%s: not a setting", key); return; }
  if (!settings::validPin(rp) || !settings::validPin(pp) || rp == pp) { logf("config/%s refused: pins 4, 5, 12-15, two different", key); return; }
  if (rp == S.relayPin && pp == S.pwmPin && rh == S.relayHigh && ph == S.pwmHigh) return;
  S.relayPin = rp; S.pwmPin = pp; S.relayHigh = rh; S.pwmHigh = ph;
  settings::save();
  logf("config/%s: pins changed, restarting", key);
  restarts::because("Pins changed");
  ota::scheduleRestart(800);
}

static void onMessage(char *t, byte *payload, unsigned int len) {
  Serial.printf("\r\nMqtt in [%s] >", t);
  Serial.write(payload, len);
  Serial.print("<");
  if (!strcmp(t, devTopic("name"))) { onName(payload, len); return; }   // empty: the name was cleared
  if (len == 0) return;
  const int v = fanlogic::payloadNumber(payload, len);

  const bool isTemp = S.tempTopic == t, isHum = S.humTopic == t;
  if (isTemp || isHum) {
    if (isdigit(payload[0]) || payload[0] == '-') (isTemp ? automode::outdoorTemp : automode::outdoorHumidity)(number(payload, len));
    return;
  }

  // allfans: copy the command to this fan's own topic, which then applies it. Retained, except
  // cmd/webui and cmd/reboot: a kept "1" would do it again at each reconnect.
  const char *rest = after(t, "allfans");
  if (rest) {
    char dst[112], num[8];
    snprintf(dst, sizeof dst, "%s/%s/%s", S.prefix.c_str(), settings::topicName(), rest);
    if (!strncmp(rest, "cmd2/", 5)) {                    // as it came: a trigger can be -2.5
      const unsigned int n = len < sizeof num - 1 ? len : sizeof num - 1;
      memcpy(num, payload, n); num[n] = 0;
    } else itoa(v, num, 10);
    client.publish(dst, num, strcmp(rest, "cmd/webui") != 0 && strcmp(rest, "cmd/reboot") != 0);
    Serial.printf("\r\nMqtt out [%s] >%s<", dst, num);
    return;
  }

  rest = after(t, settings::topicName());
  if (!rest) return;
  // Just after connecting these are what the broker kept, not someone's hand.
  const bool byHand = !catchingUp();
  if (!strncmp(rest, "config/", 7))      onConfig(rest + 7, payload, len);
  else if (!strcmp(rest, "cmd/webui"))   web::remote(payload[0] == '1' || (len > 1 && payload[0] == 'o' && payload[1] == 'n'));
  else if (!strcmp(rest, "owner")) {
    if ((len != 4 || memcmp(payload, settings::mac4(), 4)) && (!ownerNoted || millis() - ownerNoted > 600000)) {
      ownerNoted = millis() | 1;
      char o[8] = ""; memcpy(o, payload, len < 7 ? len : 7);
      logf("WARNING: the name \"%s\" is also used by unit %s", settings::topicName(), o);
    }
  }
  else if (!strcmp(rest, "cmd/run")) {
    const int run = payload[0] == '0' ? 0 : payload[0] == '1' ? 1 : 2;
    if (byHand) automode::runByHand(run);
    fan::cmdRun(run);
  }
  else if (!strcmp(rest, "cmd/speed")) {
    if (byHand) automode::speedByHand(constrain(v, 0, 100));
    fan::cmdSpeed(v);
  }
  else if (!strcmp(rest, "cmd/reboot")) {                // never a kept one: that would go on for ever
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
  char willTopic[112];
  snprintf(willTopic, sizeof willTopic, "%s/%s/msg/msg", S.prefix.c_str(), settings::topicName());
  Serial.printf("\r\nMQTT: connecting to %s:%u as %s ...", S.host.c_str(), (unsigned)S.port, settings::deviceId());
  // Copies: the page may save new settings while this waits for the broker.
  const String user = S.user, pw = S.pw;
  const bool auth = user.length() > 0;
  if (client.connect(settings::deviceId(), auth ? user.c_str() : nullptr, auth ? pw.c_str() : nullptr, willTopic, 1, true, WILL_PAYLOAD)) {
    Serial.print("connected");
    logf("connected to %s as %s, topics %s/%s/...", S.host.c_str(), settings::deviceId(), S.prefix.c_str(), settings::topicName());
    lastRc = 0; ever = true; downSince = 0;
    if (wantNamePub) {           // the page's name first, so the broker's retained one agrees
      wantNamePub = false;
      client.publish(devTopic("name"), S.name.c_str(), true);
    }
    client.subscribe(devTopic("name"), 1);
    client.subscribe(topic("cmd/#"), 1);
    client.subscribe(topic("config/#"), 1);
    if (S.name.length()) client.subscribe(topic("owner"), 1);
    char sub[80];
    snprintf(sub, sizeof sub, "%s/allfans/cmd/#", S.prefix.c_str());
    client.subscribe(sub, 1);
    snprintf(sub, sizeof sub, "%s/allfans/cmd2/#", S.prefix.c_str());
    client.subscribe(sub, 1);
    client.subscribe(topic("cmd2/#"), 1);
    if (S.tempTopic.length()) client.subscribe(S.tempTopic.c_str());
    if (S.humTopic.length()) client.subscribe(S.humTopic.c_str());
    connectedAt = millis();
    up = true;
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
static String haTopic(const char *id) { return String("homeassistant/device/farmfan_") + id + "/config"; }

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
  const String t = haTopic(settings::mac4());
  if (!S.ha) { client.publish(t.c_str(), (const uint8_t *)"", 0, true); return; }   // empty: remove it
  const String ip = WiFi.localIP().toString(), base = S.prefix + "/" + settings::topicName(), dev = S.prefix + "/dev/" + settings::mac4();
  const ha::Info i = {base.c_str(), dev.c_str(), settings::mac4(), settings::topicName(), settings::deviceId(), ip.c_str(),
                      BOARD_NAME, FW_VERSION, FAN_HAS_SPEED != 0, S.kwDiv > 0};
  const size_t n = publishWritten(t, [&i](Print &o) { ha::write(o, i); });
  publishWritten(haTopic("allfans"), [](Print &o) { ha::writeAll(o, S.prefix.c_str()); });
  if (n) logf("announced to Home Assistant (%u bytes)", (unsigned)n);
  else logf("couldn't announce to Home Assistant");
}

void begin() {
  wifiClient.setTimeout(3000);         // ms on this core: a dead broker never holds loop() long
  client.setSocketTimeout(3);
  client.setKeepAlive(15);
  client.setCallback(onMessage);
  downSince = millis() | 1;
  reconnect();
}

void reconnect() { wantReconnect = true; }            // may come from the page: loop() does it
void nameChanged() { wantNamePub = true; reconnect(); }

static void applySettings() {
  wantReconnect = false;
  if (client.connected()) client.disconnect();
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
    if (wantAnnounce && !catchingUp()) sendAnnouncement();   // once what the broker kept is in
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
  if (!downSince) { downSince = millis() | 1; if (ever) logf("connection to the broker lost"); }
  nWaiting = 0;
  // Not connected: the outputs are left exactly as they are.
  if (!configured || WiFi.status() != WL_CONNECTED) return;
  if (millis() - lastAttempt < RETRY_MS) return;
  lastAttempt = millis();
  connectNow();
  up = client.connected();
}

}  // namespace mqtt
