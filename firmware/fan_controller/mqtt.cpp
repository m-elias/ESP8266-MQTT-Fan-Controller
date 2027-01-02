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
#include "wiring.h"
#include "inverter.h"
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
static bool wantOwner = false;          // nobody has marked the name as theirs yet
static bool othersName = false;         // another unit has: its kept messages are left alone
static bool wantWiring = false;         // config/wiring on the broker isn't what this board uses
static bool heardMax = false;           // the broker kept an output at 100 % for this name
static uint32_t wiringSentAt = 0;       // the new connection's start (below) was sent
static uint32_t downSince = 0;          // not connected since (0 = connected)
static int lastRc = 0;
static bool up = false;                 // connected, as of the last loop() (safe to read from anywhere)
static volatile bool wantReconnect = false;
static bool wantAnnounce = false;       // tell Home Assistant what this fan is
static uint32_t connectedAt = 0;
static const uint32_t CATCH_UP_MS = 5000;
static const uint32_t NAME_WAIT_MS = 1500;     // no name saved: how long to wait for the broker to send one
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

// Connected, but the unit's own topics aren't in use yet: it may still hear its name (connectNow()).
static bool wantTopics = false;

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
  if (!client.connected() || wantTopics) return;         // startTopics() sends the whole state
  client.publish(topic(sub), payload, true);
  Serial.printf("\r\nMqtt out [%s] >%s<", topic(sub), payload);
}

bool connected() { return up; }
bool everConnected() { return ever; }
uint32_t downFor() { return up || !downSince ? 0 : millis() - downSince; }
bool catchingUp() { return up && (wantTopics || millis() - connectedAt < CATCH_UP_MS); }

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
  if (settings::modbus()) return inverter::status().kw;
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
  if (S.kwDiv > 0 || settings::modbus()) { char k[12]; dtostrf(kw(), 1, 1, k); pub("state/kw", k); }
  if (settings::modbus()) {
    const inverter::Status &v = inverter::status();
    char j[120], h[12], m[12];
    dtostrf(v.hz, 1, 1, h); dtostrf(v.amps, 1, 1, m);
    snprintf(j, sizeof j, "{\"link\":%u,\"hz\":%s,\"amps\":%s,\"volts\":%u,\"fault\":\"%s\",\"err\":%u}",
             v.link, h, m, (unsigned)v.volts, v.link ? inverter::faultText(v.fault) : "Doesn't answer", v.fault);
    pub("state/inverter", j);
  }
  static uint8_t slow = 0;
  if (slow++ % 15 == 0) { itoa(WiFi.RSSI(), a, 10); pub("state/rssi", a); }      // every 30 s
}

// The fan settings that come over config/..., as one retained JSON.
void pubConfig() {
  if (!can_yield() || !client.connected() || wantTopics) return;
  char j[200], div[12];
  dtostrf(S.kwDiv, 1, 2, div);
  snprintf(j, sizeof j, "{\"wiring\":%u,\"pwmmax\":%u,"
                        "\"ondelay\":%u,\"resume\":%u,\"nocontact\":%u,\"kwzero\":%u,\"kwdiv\":%s,\"ha\":%u}",
           S.wiring, S.pwmMax, S.onDelay, S.resume, S.noContact, S.kwZero, div, S.ha);
  client.publish(topic("state/config"), j, true);
}

// Who this unit is, retained under its own ID, so a new one shows up by itself.
static void pubInfo() {
  char j[200];
  snprintf(j, sizeof j, "{\"id\":\"%s\",\"name\":\"%s\",\"ip\":\"%s\",\"fw\":\"" FW_VERSION "\",\"topics\":\"%s/%s\"}",
           settings::deviceId(), S.name.c_str(), WiFi.localIP().toString().c_str(), S.prefix.c_str(), settings::topicName());
  client.publish(devTopic("info"), j, true);
}
// Whose the name is, retained: to catch two units given the same one, and so that a unit only ever
// clears up topics that are its own. A mark of another unit is left (only takeOver() replaces it).
static void pubOwner() { if (S.name.length()) client.publish(topic("owner"), settings::mac4(), true); }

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

// The inverter connection (wiring.h) belongs to the board, so what the broker kept is only taken by a
// board that has none yet; any other puts its own back. After a change the fan must not start from
// what was kept for the old one: until the broker has the new start (stopped, manual), kept
// commands for it are passed over (startsFresh()).
static void onWiring(int v) {
  if (FAN_FIXED_WIRING || fan::changingWiring() || v == S.wiring) return;
  if (catchingUp() && (S.wiring || settings::newWiring())) { wantWiring = true; return; }
  const char *e = fan::changeWiring(v, catchingUp() && heardMax);
  if (e) { logf("config/wiring: %s", e); wantWiring = true; }
}
static bool startsFresh() { return settings::newWiring() && catchingUp(); }

static float number(const byte *p, unsigned int len) {
  char b[16];
  if (len > sizeof b - 1) len = sizeof b - 1;
  memcpy(b, p, len); b[len] = 0;
  return atof(b);
}

static void clearTopic(const char *t) { client.publish(t, (const uint8_t *)"", 0, true); }

// config/<key>: the fan settings over MQTT (retained), checked like the page's.
static void onConfig(const char *key, const byte *payload, unsigned int len) {
  const int v = fanlogic::payloadNumber(payload, len);
  const bool on = payload[0] == '1';
  if (!strcmp(key, "wiring"))       { onWiring(v); return; }
  // These two are kept under cmd/, where Home Assistant sets them; here they are only passed on.
  const bool od = !strcmp(key, "ondelay");
  if (od || !strcmp(key, "pwmmax")) {
    if (od) fan::cmdOnDelay(v); else if (!startsFresh()) { heardMax = true; fan::cmdPwmMax(v); }
    char n[8]; utoa(od ? S.onDelay : S.pwmMax, n, 10);
    client.publish(topic(od ? "cmd/ondelay" : "cmd/pwmmax"), n, true);
    clearTopic(topic(od ? "config/ondelay" : "config/pwmmax"));
    pubConfig(); return;
  }
  // Up to test-29 the pins were separate settings: clear a kept one.
  for (const char *k : {"rpin", "rhigh", "ppin", "phigh", "pwmtype"})
    if (!strcmp(key, k)) { char c[24]; snprintf(c, sizeof c, "config/%s", k); clearTopic(topic(c)); return; }
  if (!strcmp(key, "resume"))       { if (S.resume != on) { S.resume = on; settings::save(); } pubConfig(); return; }
  if (!strcmp(key, "nocontact")) {
    const uint8_t n = v == 0 ? 0 : constrain(v, 10, 60);
    if (S.noContact != n) { S.noContact = n; settings::save(); inverter::guardChanged(); }
    pubConfig(); return;
  }
  if (!strcmp(key, "after"))        return;              // no longer a setting: a kept one from before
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
  logf("config/%s: not a setting", key);
}

static bool onRename(const char *t, const byte *payload, unsigned int len);

static void onMessage(char *t, byte *payload, unsigned int len) {
  Serial.printf("\r\nMqtt in [%s] >", t);
  Serial.write(payload, len);
  Serial.print("<");
  if (!strcmp(t, devTopic("name"))) { onName(payload, len); return; }   // empty: the name was cleared
  if (onRename(t, payload, len)) return;
  if (len == 0) return;
  const int v = fanlogic::payloadNumber(payload, len);

  const bool isTemp = S.tempTopic == t, isHum = S.humTopic == t;
  if (isTemp || isHum) {
    if (isdigit(payload[0]) || payload[0] == '-') (isTemp ? automode::outdoorTemp : automode::outdoorHumidity)(number(payload, len));
    return;
  }

  const char *rest = after(t, settings::topicName());
  if (!rest) return;
  // Just after connecting these are what the broker kept, not someone's hand.
  const bool byHand = !catchingUp();
  if (!strncmp(rest, "config/", 7))      onConfig(rest + 7, payload, len);
  else if (!strcmp(rest, "cmd/webui"))   web::remote(payload[0] == '1' || (len > 1 && payload[0] == 'o' && payload[1] == 'n'));
  else if (!strcmp(rest, "owner")) {
    const bool other = len != 4 || memcmp(payload, settings::mac4(), 4);
    wantOwner = false;
    othersName = other;
    if (other && (!ownerNoted || millis() - ownerNoted > 600000)) {
      ownerNoted = millis() | 1;
      char o[8] = ""; memcpy(o, payload, len < 7 ? len : 7);
      logf("WARNING: the name \"%s\" is also used by unit %s", settings::topicName(), o);
    }
  }
  else if (!strcmp(rest, "cmd/run")) {
    const int run = payload[0] == '0' ? 0 : payload[0] == '1' ? 1 : 2;
    if (run <= 1 && startsFresh()) return;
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
    if (!strcmp(what, "mode") && startsFresh()) return;
    automode::set(what, number(payload, len));
  }
  else if (!strcmp(rest, "cmd/pwmmax"))  { if (!startsFresh()) { heardMax = true; fan::cmdPwmMax(v); } }   // (cmd/pwmtype: the connection sets that now)
  else if (!strcmp(rest, "cmd/pwm"))     fan::cmdPwm(v);
  else if (!strcmp(rest, "cmd/ondelay")) fan::cmdOnDelay(v);
}

// ---- A new name ----
// The topics carry the name, so a rename moves them: (1) look at what the broker holds under the new
// name, (2) write this unit's settings there, or take over what another unit left, (3) once that is
// in use, clear everything under the old name. What is still to do is noted in flash, so a power
// cut or a lost link at any point only means it goes on at the next connection. The fan itself is
// left alone throughout.
//
// SYNC: a message to ourselves. The broker answers in order, so once it is back, everything asked
// for before it has come and everything sent before it has arrived.
enum class Step : uint8_t { Idle, Look, LookLive, Settle, Owner, Sweep, Last };
static Step step = Step::Idle;
static uint32_t stepAt = 0, heardAt = 0;
static uint16_t syncNo = 0;
static bool synced = false;
static uint32_t failedAt = 0;             // a step got no answer: again after RETRY_RENAME_MS, or at the next connection
static const uint32_t RETRY_RENAME_MS = 10UL * 60 * 1000;
static const uint32_t SYNC_MS = 15000, LIVE_MS = 6000, QUIET_MS = 3000, SWEEP_MAX_MS = 60000;
static char owner[8];                   // the mark under the name being looked at
static int8_t keptType = -1;            // the speed signal its settings are for (wiring.h), -1 = not known
static uint8_t nStatus = 0;             // status messages heard there: more than the kept one = a live unit
static uint16_t nFound = 0;
static String oldN;                     // the name being cleared up
static const char *const KINDS[] = {"cmd2/#", "cmd/#", "config/#", "state/#", "msg/#"};   // cmd2 first: Node-RED answers to it

static const char *under(const String &name, const char *sub) {
  static char t[112];
  snprintf(t, sizeof t, "%s/%s/%s", S.prefix.c_str(), name.c_str(), sub);
  return t;
}
static void go(Step s) {
  step = s; stepAt = heardAt = millis();
  synced = false;
  char n[8]; utoa(++syncNo, n, 10);
  client.publish(devTopic("sync"), n, false);
}

static bool isOurs() { return !S.name.length() || !strcmp(owner, settings::mac4()); }   // the device ID is always ours

// A message during a rename. True: it was for that, not for the fan.
static bool onRename(const char *t, const byte *payload, unsigned int len) {
  if (!strcmp(t, devTopic("sync"))) {
    if (len && len < 8) { char n[8] = ""; memcpy(n, payload, len); if (atoi(n) == syncNo) synced = true; }
    return true;
  }
  const bool looking = step == Step::Look || step == Step::LookLive;
  if (!looking && step != Step::Owner && step != Step::Sweep) return false;
  const String name = looking ? String(settings::topicName()) : oldN;
  const char *rest = after(t, name.c_str());
  if (!rest) return false;
  if (!len) return true;
  if (!strcmp(rest, "owner")) {
    memset(owner, 0, sizeof owner);
    memcpy(owner, payload, len < sizeof owner ? len : sizeof owner - 1);
  } else if (looking) {
    if (!strcmp(rest, "msg/msg")) nStatus++; else nFound++;
    if (!strcmp(rest, "cmd/pwmtype")) keptType = payload[0] != '0';       // the old sketch's
    if (!strcmp(rest, "config/wiring")) { const int w = fanlogic::payloadNumber(payload, len); if (w > 0 && w < wiring::COUNT) keptType = wiring::LIST[w].speedType; }
  } else if (step == Step::Sweep) {
    char c[112];                        // t is in the buffer that publishing uses
    strlcpy(c, t, sizeof c);
    clearTopic(c);
    nFound++;
    heardAt = millis();
  }
  return true;
}

// Connected with a new name: first see what is there already.
static void look() {
  owner[0] = 0; nStatus = 0; nFound = 0; keptType = -1;
  for (const char *k : {"owner", "msg/msg", "cmd/#", "cmd2/#", "config/#"}) client.subscribe(topic(k), 0);
  go(Step::Look);
}

static void put(const char *sub, float v, uint8_t decimals = 0) {
  char b[16]; dtostrf(v, 1, decimals, b);
  client.publish(topic(sub), b, true);
}
// This unit's settings and what the fan was told, as the kept commands under the new name.
static void carryOver() {
  const fan::State st = fan::state();
  put("cmd/run", fan::commandedOn());
  put("cmd/speed", st.speed);
  put("cmd/pwm", st.pwm);
  for (const char *k : {"cmd/pwmtype", "cmd/reboot", "cmd/webui", "config/pwmmax", "config/ondelay"}) clearTopic(topic(k));   // cmd/... has the last two
  put("cmd2/mode", S.mode);
  put("cmd2/triggertemp", S.trigger, 1);
  put("cmd2/dryingspdfactor", S.dryFactor);
  put("cmd2/minspddrying", S.dryMin);
  put("cmd2/maxspddrying", S.dryMax);
  if (S.wiring) put("config/wiring", S.wiring);
  put("cmd/pwmmax", S.pwmMax);
  put("cmd/ondelay", S.onDelay);
  put("config/resume", S.resume);
  if (settings::modbus()) put("config/nocontact", S.noContact);
  put("config/kwzero", S.kwZero);
  put("config/kwdiv", S.kwDiv, 2);
  put("config/ha", S.ha);
  client.publish(topic("config/temptopic"), S.tempTopic.c_str(), true);
  client.publish(topic("config/humtopic"), S.humTopic.c_str(), true);
}

static String haTopic(const char *id);
static void startTopics();

// What is under the new name is known: take it into use.
static void takeOver() {
  for (const char *k : {"owner", "msg/msg", "cmd/#", "cmd2/#", "config/#"}) client.unsubscribe(topic(k));
  const uint8_t f = settings::newName();
  const bool live = !isOurs() && nStatus > 1;
  if (live) {
    // Two units with one name: as before, both listen to it. Nothing of the other one's is touched.
    logf("WARNING: \"%s\" is in use by %s%s: give one of them another name", settings::topicName(), owner[0] ? "unit " : "another unit", owner);
  } else {
    // A unit that had no name takes the settings of the one it replaces; one that had a name keeps its own.
    if ((f & settings::NN_CARRY) || !(f & settings::NN_UNNAMED) || (!nFound && !owner[0])) {
      settings::setNewName(f | settings::NN_CARRY);
      carryOver();
      logf("settings written to %s/%s/...", S.prefix.c_str(), settings::topicName());
    } else logf("taking over the settings under %s/%s/...", S.prefix.c_str(), settings::topicName());
    // Its output at 100 % was for the other kind of speed signal: far too fast or slow with this one.
    if (S.wiring && keptType >= 0 && keptType != S.pwmType) { put("cmd/pwmmax", S.pwmMax); clearTopic(topic("config/pwmmax")); }
    if (!isOurs() && settings::validId(owner)) {
      // The unit that had the name is gone: its own entries go too. Should it come back, it makes them again.
      logf("replaces unit %s, which is off", owner);
      const String d = String("dev/") + owner;
      clearTopic(under(d, "name"));
      clearTopic(under(d, "info"));
      clearTopic(haTopic(owner).c_str());
    }
    pubOwner();
  }
  startTopics();
  if (live) wantOwner = false;
  go(Step::Settle);
}

static void endSweep() { for (const char *k : KINDS) client.unsubscribe(under(oldN, k)); }

static void renameLoop() {
  const uint32_t age = millis() - stepAt;
  if (step != Step::Idle && !synced && age > SYNC_MS) {
    logf("the broker didn't answer: the new name's clean-up goes on later");
    if (step == Step::Sweep) endSweep();
    step = Step::Idle; failedAt = millis() | 1;
    if (wantTopics) startTopics();
    return;
  }
  switch (step) {
    case Step::Look:
      if (!synced) return;
      if (isOurs() || !nStatus) { takeOver(); return; }
      step = Step::LookLive; stepAt = millis();              // another unit was here: is it still on?
      return;
    case Step::LookLive:
      if (nStatus > 1 || age > LIVE_MS) takeOver();
      return;
    case Step::Settle:
      if (synced) { settings::setNewName(0); step = Step::Idle; }
      return;
    case Step::Idle: {
      if (wantTopics || catchingUp() || wantAnnounce || (failedAt && millis() - failedAt < RETRY_RENAME_MS)) return;
      failedAt = 0;
      if (settings::newName()) { reconnect(); return; }      // not in use as it should be yet: from the start
      oldN = settings::oldName();
      if (!oldN.length()) return;
      if (oldN == settings::topicName()) { settings::forgetOldName(oldN); return; }
      owner[0] = 0; nFound = 0;
      client.subscribe(under(oldN, "owner"), 0);
      go(Step::Owner);
      return;
    }
    case Step::Owner:
      if (!synced) return;
      client.unsubscribe(under(oldN, "owner"));
      // Only what is surely this unit's: marked so, or under its own device ID. The mark goes last,
      // so with none there is nothing left to do.
      if (oldN != settings::deviceId() && strcmp(owner, settings::mac4())) {
        if (owner[0]) logf("old name \"%s\" belongs to unit %s now: left alone", oldN.c_str(), owner);
        settings::forgetOldName(oldN);
        step = Step::Idle;
        return;
      }
      clearTopic(under(oldN, "cmd2/mode"));
      clearTopic(under(oldN, "state/config"));               // may be longer than this unit can receive
      for (const char *k : KINDS) client.subscribe(under(oldN, k), 0);
      go(Step::Sweep);
      return;
    case Step::Sweep:
      // Until nothing has come for a while: others may still answer to what was cleared.
      if (synced && millis() - heardAt > QUIET_MS) {
        endSweep();
        clearTopic(under(oldN, "owner"));
        go(Step::Last);
      } else if (age > SWEEP_MAX_MS) {
        logf("something keeps writing to %s/%s/...: not cleared up", S.prefix.c_str(), oldN.c_str());
        endSweep();
        step = Step::Idle; failedAt = millis() | 1;
      }
      return;
    case Step::Last:
      if (!synced) return;
      logf("old name \"%s\" cleared up: %u messages removed", oldN.c_str(), (unsigned)nFound);
      settings::forgetOldName(oldN);
      step = Step::Idle;
      return;
    default: return;
  }
}

// Once what the broker kept is in: what it should hold about the inverter connection.
static void wiringLoop() {
  if (wantTopics || catchingUp() || fan::changingWiring()) return;
  if (settings::newWiring() && !othersName) {
    if (!wiringSentAt) {
      put("cmd/run", fan::commandedOn());
      put("cmd2/mode", S.mode);
      put("cmd/pwmmax", S.pwmMax);
      wantWiring = true;
      wiringSentAt = millis() | 1;
    } else if (millis() - wiringSentAt > CATCH_UP_MS) { settings::wiringKnown(); wiringSentAt = 0; }   // still connected: it has arrived
  }
  if (wantWiring) {
    wantWiring = false;
    if (!othersName) put("config/wiring", S.wiring);
  }
}

static void startTopics() {
  wantTopics = false;
  othersName = wantWiring = heardMax = false;
  wiringSentAt = 0;
  connectedAt = millis();                                    // what the broker kept comes from here on
  wantOwner = S.name.length() > 0;
  client.subscribe(topic("cmd/#"), 1);
  client.subscribe(topic("config/#"), 1);
  if (S.name.length()) client.subscribe(topic("owner"), 1);
  client.subscribe(topic("cmd2/#"), 1);
  if (S.tempTopic.length()) client.subscribe(S.tempTopic.c_str());
  if (S.humTopic.length()) client.subscribe(S.humTopic.c_str());
  pubAllState();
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
    step = Step::Idle; failedAt = 0;
    if (wantNamePub || (settings::newName() & settings::NN_PAGE)) {   // the page's name first, so the broker's retained one agrees
      wantNamePub = false;
      client.publish(devTopic("name"), S.name.c_str(), true);
    }
    client.subscribe(devTopic("name"), 1);
    client.subscribe(devTopic("sync"), 0);
    connectedAt = millis();
    up = true;
    wantAnnounce = true;
    // No name saved: the broker may be about to send one. First hear it, so that commands kept
    // under the device ID (from before it was named) can't start a fan that has a name by now,
    // and nothing about this fan is left behind under that ID.
    wantTopics = true;
    if (settings::newName()) look();
    else if (S.name.length()) startTopics();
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
                      BOARD_NAME, FW_VERSION, FAN_HAS_SPEED != 0, S.kwDiv > 0 || settings::modbus(), !FAN_FIXED_WIRING, settings::modbus()};
  const size_t n = publishWritten(t, [&i](Print &o) { ha::write(o, i); });
  // Up to test-22 every fan also announced an "All fans" device; the broker still has it: remove it.
  client.publish(haTopic("allfans").c_str(), (const uint8_t *)"", 0, true);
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
    client.loop();                        // one message at a time; all the broker kept come at once
    for (uint8_t i = 0; i < 8 && wifiClient.available() && !wantReconnect && client.connected(); i++) client.loop();
    if (!wantReconnect && client.connected()) {
      if (wantTopics && step == Step::Idle && millis() - connectedAt >= NAME_WAIT_MS) startTopics();
      if (wantOwner && !catchingUp()) { wantOwner = false; pubOwner(); }
      wiringLoop();
      renameLoop();
    }
    if (wantAnnounce && !catchingUp()) sendAnnouncement();   // once what the broker kept is in
    if (nWaiting && !wantTopics) {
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
