// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"
#include "board.h"
#include "src/webui/platform.h"   // Preferences (on the ESP8266, a stand-in on LittleFS)

namespace settings {

Settings S;

bool validPin(int pin) {
  // 4, 5, 12, 13, 14, 15 are free; 0 is the FLASH button, 2 and 16 are the board's LEDs, 1/3 the serial port
  return pin == 4 || pin == 5 || pin == 12 || pin == 13 || pin == 14 || pin == 15;
}

bool validId(const String &s) {
  if (s.length() < 1 || s.length() > 23) return false;
  for (size_t i = 0; i < s.length(); i++) {
    const char c = s[i];
    if (!isalnum((unsigned char)c) && c != '-' && c != '_') return false;
  }
  return true;
}

String idHostname(const String &id) {
  String h = id;
  h.toLowerCase();
  h.replace('_', '-');
  while (h.startsWith("-")) h.remove(0, 1);
  while (h.endsWith("-")) h.remove(h.length() - 1);
  return h;
}

void begin() {
  Preferences p;
  p.begin("fan", true);
  String def = "fan-" + String(ESP.getChipId() & 0xFFFF, HEX);
  S.id        = p.getString("id", def);
  if (!validId(S.id)) S.id = def;
  S.hostFromId = p.getBool("hostid", true);
  S.host      = p.getString("host", "192.168.12.253");
  S.port      = p.getUShort("port", 1883);
  S.user      = p.getString("user", "fans");
  S.pw        = p.getString("pw", "");
  S.prefix    = p.getString("prefix", "farm/fans");
  S.pwmType   = p.getUChar("pwmtype", 0) ? 1 : 0;
  S.pwmMax    = constrain((int)p.getUShort("pwmmax", 300), 0, 1023);
  S.onDelay   = constrain((int)p.getUChar("ondelay", 60), 5, 120);
  S.resume    = p.getBool("resume", false);
  S.resumeAfter = constrain((int)p.getUShort("after", 120), 10, 3600);
  S.relayPin  = p.getUChar("rpin", FAN_DEFAULT_RELAY_PIN);
  S.relayHigh = p.getBool("rhigh", FAN_DEFAULT_RELAY_HIGH);
  S.pwmPin    = p.getUChar("ppin", FAN_DEFAULT_PWM_PIN);
  S.pwmHigh   = p.getBool("phigh", FAN_DEFAULT_PWM_HIGH);
  p.end();
  if (!validPin(S.relayPin) || !validPin(S.pwmPin) || S.relayPin == S.pwmPin) {
    S.relayPin = FAN_DEFAULT_RELAY_PIN; S.pwmPin = FAN_DEFAULT_PWM_PIN;
  }
}

void save() {
  Preferences p;
  p.begin("fan", false);
  p.putString("id", S.id);
  p.putBool("hostid", S.hostFromId);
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
