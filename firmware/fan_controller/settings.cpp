// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"
#include "board.h"
#include "app_config.h"   // FAN_MQTT_* (secrets.h)
#include "src/webui/platform.h"   // Preferences (on the ESP8266, a stand-in on LittleFS)

namespace settings {

Settings S;

bool validPin(int pin) {
  static const uint8_t pins[] = FAN_PINS;
  for (uint8_t p : pins) if (p == pin) return true;
  return false;
}
bool validPins(int relay, int pwm) { return validPin(relay) && (!FAN_HAS_SPEED || (validPin(pwm) && pwm != relay)); }

bool validId(const String &s) {
  if (s.length() < 1 || s.length() > 23) return false;
  for (size_t i = 0; i < s.length(); i++) {
    const char c = s[i];
    if (!isalnum((unsigned char)c) && c != '-' && c != '_') return false;
  }
  return true;
}

static char s_mac4[5], s_devId[12];
const char *mac4() {
  if (!s_mac4[0]) snprintf(s_mac4, sizeof s_mac4, "%04x", (unsigned)(ESP.getChipId() & 0xFFFF));
  return s_mac4;
}
const char *deviceId() {
  if (!s_devId[0]) snprintf(s_devId, sizeof s_devId, "fan-%s", mac4());
  return s_devId;
}
const char *topicName() { return S.name.length() ? S.name.c_str() : deviceId(); }

static uint8_t s_new = 0;
static String s_old;                // former names, comma after each
uint8_t newName() { return s_new; }
void setNewName(uint8_t f) {
  if (f == s_new) return;
  s_new = f;
  Preferences p;
  p.begin("fan", false);
  if (f) p.putUChar("newname", f); else p.remove("newname");
  p.end();
}
String oldName() { return s_old.substring(0, s_old.indexOf(',')); }
static void saveOld() {
  Preferences p;
  p.begin("fan", false);
  if (s_old.length()) p.putString("oldnames", s_old); else p.remove("oldnames");
  p.end();
}
static bool dropOld(const String &name) {
  const String all = "," + s_old, one = "," + name + ",";
  const int at = all.indexOf(one);
  if (at < 0) return false;
  s_old = s_old.substring(0, at) + s_old.substring(at + name.length() + 1);
  return true;
}
void forgetOldName(const String &name) { if (dropOld(name)) saveOld(); }

bool setName(const String &name, bool byPage) {
  if (name.length() && !validId(name)) return false;
  if (name == S.name) return true;
  // First the notes, then the name: a power cut in between leaves a note about the name still
  // in use, which does no harm.
  const String was = topicName(), now = name.length() ? name : String(deviceId());
  dropOld(was);
  dropOld(now);
  if (s_old.length() < 120) s_old += was + ",";
  saveOld();
  setNewName(NN_NEW | (byPage ? NN_PAGE : 0) | (s_new ? s_new & NN_UNNAMED : S.name.length() ? 0 : NN_UNNAMED));
  S.name = name;
  Preferences p;
  p.begin("fan", false);
  if (name.length()) p.putString("name", name); else p.remove("name");
  p.end();
  return true;
}

static bool s_brokerSaved = false;
bool brokerOverridden() { return s_brokerSaved; }

void brokerDefaults() {
  Preferences p;
  p.begin("fan", false);
  for (const char *k : {"host", "port", "user", "pw", "prefix"}) p.remove(k);
  p.end();
  s_brokerSaved = false;
  S.host = FAN_MQTT_HOST; S.port = FAN_MQTT_PORT; S.user = FAN_MQTT_USER; S.pw = FAN_MQTT_PASS; S.prefix = FAN_MQTT_PREFIX;
}

void begin() {
  Preferences p;
  p.begin("fan", true);
  // The name: saved as "name"; before this firmware the client ID ("id") was also the topics'
  // name, so a unit with a changed one keeps its topics.
  S.name      = p.getString("name", "");
  if (!S.name.length()) { const String old = p.getString("id", ""); if (old.length() && old != deviceId()) S.name = old; }
  if (S.name.length() && !validId(S.name)) S.name = "";
  s_new = p.getUChar("newname", 0);
  s_old = p.getString("oldnames", "");
  s_brokerSaved = p.isKey("host");
  S.host      = p.getString("host", FAN_MQTT_HOST);
  S.port      = p.getUShort("port", FAN_MQTT_PORT);
  S.user      = p.getString("user", FAN_MQTT_USER);
  S.pw        = p.getString("pw", FAN_MQTT_PASS);
  S.prefix    = p.getString("prefix", FAN_MQTT_PREFIX);
  S.pwmType   = p.getUChar("pwmtype", 0) ? 1 : 0;
  S.pwmMax    = constrain((int)p.getUShort("pwmmax", 300), 0, 1023);
  S.onDelay   = constrain((int)p.getUChar("ondelay", FAN_DEFAULT_ONDELAY), 5, 120);
  S.resume    = p.getBool("resume", true);
  S.relayPin  = p.getUChar("rpin", FAN_DEFAULT_RELAY_PIN);
  S.relayHigh = p.getBool("rhigh", FAN_DEFAULT_RELAY_HIGH);
  S.pwmPin    = p.getUChar("ppin", FAN_DEFAULT_PWM_PIN);
  S.pwmHigh   = p.getBool("phigh", FAN_DEFAULT_PWM_HIGH);
  S.ha        = p.getBool("ha", true);
  S.mode      = p.getUChar("mode", 0);
  if (S.mode > 3) S.mode = 0;
  S.trigger   = p.getFloat("trig", 15);
  S.dryFactor = p.getUChar("dfac", 8);
  S.dryMin    = p.getUChar("dmin", 20);
  S.dryMax    = p.getUChar("dmax", 75);
  S.tempTopic = p.getString("ttop", "weather/ecowitt900/tempOutC");
  S.humTopic  = p.getString("htop", "weather/ecowitt900/humidityOut");
  S.kwZero    = p.getUShort("kwz", 0);
  S.kwDiv     = p.getFloat("kwd", 0);
  p.end();
  if (FAN_FIXED_WIRING) S.relayHigh = FAN_DEFAULT_RELAY_HIGH;
  if (!validPins(S.relayPin, S.pwmPin)) {
    S.relayPin = FAN_DEFAULT_RELAY_PIN; S.pwmPin = FAN_DEFAULT_PWM_PIN;
  }
}

// The fan settings (the broker is saveBroker()'s, the name setName()'s).
void save() {
  Preferences p;
  p.begin("fan", false);
  p.putUChar("pwmtype", S.pwmType);
  p.putUShort("pwmmax", S.pwmMax);
  p.putUChar("ondelay", S.onDelay);
  p.putBool("resume", S.resume);
  p.putUChar("rpin", S.relayPin);
  p.putBool("rhigh", S.relayHigh);
  p.putUChar("ppin", S.pwmPin);
  p.putBool("phigh", S.pwmHigh);
  p.putBool("ha", S.ha);
  p.putUChar("mode", S.mode);
  p.putFloat("trig", S.trigger);
  p.putUChar("dfac", S.dryFactor);
  p.putUChar("dmin", S.dryMin);
  p.putUChar("dmax", S.dryMax);
  p.putString("ttop", S.tempTopic);
  p.putString("htop", S.humTopic);
  p.putUShort("kwz", S.kwZero);
  p.putFloat("kwd", S.kwDiv);
  p.end();
}

void saveBroker() {
  Preferences p;
  p.begin("fan", false);
  p.putString("host", S.host);
  p.putUShort("port", S.port);
  p.putString("user", S.user);
  p.putString("pw", S.pw);
  p.putString("prefix", S.prefix);
  p.end();
  s_brokerSaved = true;
}

Last loadLast() {
  Preferences p;
  Last l{0, 0};
  p.begin("fanst", true);
  l.run = p.getUChar("run", 0) ? 1 : 0;
  l.speed = constrain((int)p.getUChar("speed", 0), 0, 100);
  p.end();
  return l;
}

void saveLast(uint8_t run, uint8_t speed) {
  Preferences p;
  p.begin("fanst", false);
  p.putUChar("run", run);
  p.putUChar("speed", speed);
  p.end();
}

}  // namespace settings
