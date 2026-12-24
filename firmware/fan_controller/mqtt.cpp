// SPDX-License-Identifier: GPL-3.0-or-later
#include "mqtt.h"
#include "fan.h"
#include "fan_logic.h"
#include "settings.h"
#include <ESP8266WiFi.h>
#include <PubSubClient.h>
#include <coredecls.h>   // can_yield()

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
static volatile bool wantReconnect = false;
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
struct Waiting { char sub[16], payload[12]; };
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
void setPowerReading(int a0) { power = a0; }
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
}

static void pubAllState() {
  String id = WiFi.localIP().toString();
  id += "\r\nMAC: " + WiFi.macAddress().substring(9);
  // The end of the MAC, as in the hotspot's name (FanCtl-3B02) and the default client ID (fan-3b02).
  char tail[8]; snprintf(tail, sizeof tail, "%04x", (unsigned)(ESP.getChipId() & 0xFFFF));
  id += "\r\nID: " + String(tail);
  pub("msg/id", id.c_str());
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

static void onMessage(char *t, byte *payload, unsigned int len) {
  Serial.printf("\r\nMqtt in [%s] >", t);
  Serial.write(payload, len);
  Serial.print("<");
  if (len == 0) return;
  const int v = fanlogic::payloadNumber(payload, len);

  // allfans: copy the command to this fan's own topic (retained), which then applies it
  const char *rest = after(t, "allfans");
  if (rest) {
    char dst[112], num[8];
    snprintf(dst, sizeof dst, "%s/%s/%s", S.prefix.c_str(), S.id.c_str(), rest);
    itoa(v, num, 10);
    client.publish(dst, num, true);
    Serial.printf("\r\nMqtt out [%s] >%s<", dst, num);
    return;
  }

  rest = after(t, S.id.c_str());
  if (!rest) return;
  if (!strcmp(rest, "cmd/run"))          fan::cmdRun(payload[0] == '0' ? 0 : payload[0] == '1' ? 1 : 2);
  else if (!strcmp(rest, "cmd/speed"))   fan::cmdSpeed(v);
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
    pubAllState();
    lastStatus = millis();
  } else {
    lastRc = client.state() ? client.state() : -1;
    Serial.printf("failed, rc=%d, retry in %u s", lastRc, (unsigned)(RETRY_MS / 1000));
  }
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
