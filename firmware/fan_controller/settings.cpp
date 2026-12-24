// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"
#include "board.h"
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

void begin() {
  Preferences p;
  p.begin("fan", true);
  String def = "fan-" + String(ESP.getChipId() & 0xFFFF, HEX);
  S.id        = p.getString("id", def);
  if (!validId(S.id)) S.id = def;
  S.host      = p.getString("host", "192.168.12.253");
  S.port      = p.getUShort("port", 1883);
  S.user      = p.getString("user", "fans");
  S.pw        = p.getString("pw", "");
  S.prefix    = p.getString("prefix", "farm/fans");
  S.pwmType   = p.getUChar("pwmtype", 0) ? 1 : 0;
  S.pwmMax    = constrain((int)p.getUShort("pwmmax", 300), 0, 1023);
  S.onDelay   = constrain((int)p.getUChar("ondelay", FAN_DEFAULT_ONDELAY), 5, 120);
  S.resume    = p.getBool("resume", false);
  S.resumeAfter = constrain((int)p.getUShort("after", 120), 10, 3600);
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
  if (!validPins(S.relayPin, S.pwmPin)) {
    S.relayPin = FAN_DEFAULT_RELAY_PIN; S.pwmPin = FAN_DEFAULT_PWM_PIN;
  }
}

void save() {
  Preferences p;
  p.begin("fan", false);
  p.putString("id", S.id);
  p.putString("host", S.host);
  p.putUShort("port", S.port);
  p.putString("user", S.user);
  p.putString("pw", S.pw);
  p.putString("prefix", S.prefix);
  p.putUChar("pwmtype", S.pwmType);
  p.putUShort("pwmmax", S.pwmMax);
  p.putUChar("ondelay", S.onDelay);
  p.putBool("resume", S.resume);
  p.putUShort("after", S.resumeAfter);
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
