// The fan controller's settings (flash namespaces "fan" and "fanst"). Wi-Fi, the device name and
// the admin password are the shared web UI's. A factory reset erases these too (WEBUI_APP_NAMESPACES).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace settings {

struct Settings {
  String id;            // MQTT client ID and topic name: farm/fans/<id>/..., case matters
  bool hostFromId;      // the network name (<name>.local) follows the client ID (idHostname)
  String host;          // the broker
  uint16_t port;
  String user, pw;
  String prefix;        // topic prefix, "farm/fans"
  uint8_t pwmType;      // 0 = frequency out, 1 = analog (duty) out
  uint16_t pwmMax;      // 0..1023: the PWM value at 100 % speed
  uint8_t onDelay;      // seconds: relay off -> on at full speed (5..120)
  bool resume;          // after a restart, carry on with the last state if MQTT hasn't connected after resumeAfter s
  uint16_t resumeAfter; // seconds (10..3600)
  uint8_t relayPin, pwmPin;
  bool relayHigh, pwmHigh;
};

extern Settings S;

void begin();
void save();

// The last state the fan was told (kept only while "resume" is on), for the resume option.
struct Last { uint8_t run; uint8_t speed; };
Last loadLast();
void saveLast(uint8_t run, uint8_t speed);

bool validPin(int pin);          // a pin that may drive the relay / PWM
bool validId(const String &s);   // letters, digits, - and _ (1..23)
// The client ID as a network name: lower case, _ as -, no - at either end ("" if nothing is left).
String idHostname(const String &id);

}  // namespace settings
