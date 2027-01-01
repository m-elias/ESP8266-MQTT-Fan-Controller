// SPDX-License-Identifier: GPL-3.0-or-later
#include "mqtt.h"
#include "fan.h"
#include "fan_logic.h"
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
uint32_t downFor() { return up || !downSince ? 0 : millis() - downSince; }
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

// The fan settings that come over config/..., as one retained JSON.
void pubConfig() {
  if (!can_yield() || !client.connected()) return;
  char j[160];
  snprintf(j, sizeof j, "{\"rpin\":%u,\"rhigh\":%u,\"ppin\":%u,\"phigh\":%u,\"pwmtype\":%u,\"pwmmax\":%u,"
                        "\"ondelay\":%u,\"resume\":%u,\"after\":%u}",
           S.relayPin, S.relayHigh, S.pwmPin, S.pwmHigh, S.pwmType, S.pwmMax, S.onDelay, S.resume, S.resumeAfter);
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

  // allfans: copy the command to this fan's own topic, which then applies it. Retained, except
  // cmd/webui: a retained "1" would turn every fan's page on at each reconnect.
  const char *rest = after(t, "allfans");
  if (rest) {
    char dst[112], num[8];
    snprintf(dst, sizeof dst, "%s/%s/%s", S.prefix.c_str(), settings::topicName(), rest);
    itoa(v, num, 10);
    client.publish(dst, num, strcmp(rest, "cmd/webui") != 0);
    Serial.printf("\r\nMqtt out [%s] >%s<", dst, num);
    return;
  }

  rest = after(t, settings::topicName());
  if (!rest) return;
  if (!strncmp(rest, "config/", 7))      onConfig(rest + 7, payload, len);
  else if (!strcmp(rest, "cmd/webui"))   web::remote(payload[0] == '1' || (len > 1 && payload[0] == 'o' && payload[1] == 'n'));
  else if (!strcmp(rest, "owner")) {
    if ((len != 4 || memcmp(payload, settings::mac4(), 4)) && (!ownerNoted || millis() - ownerNoted > 600000)) {
      ownerNoted = millis() | 1;
      char o[8] = ""; memcpy(o, payload, len < 7 ? len : 7);
      logf("WARNING: the name \"%s\" is also used by unit %s", settings::topicName(), o);
    }
  }
  else if (!strcmp(rest, "cmd/run"))     fan::cmdRun(payload[0] == '0' ? 0 : payload[0] == '1' ? 1 : 2);
  else if (!strcmp(rest, "cmd/speed"))   fan::cmdSpeed(v);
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
