// The fan controller's settings (flash namespaces "fan" and "fanst"). Wi-Fi, the device name and
// the admin password are the shared web UI's. A factory reset erases these too (WEBUI_APP_NAMESPACES).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace settings {

struct Settings {
  String id;            // MQTT client ID and topic name: farm/fans/<id>/..., case matters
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
  bool ha;              // announce this fan to Home Assistant
  uint8_t mode;         // fanlogic::Mode
  float trigger;        // warming / cooling: outdoor temperature, C
  uint8_t dryFactor, dryMin, dryMax;   // drying: speed = drying capacity x factor, within min..max %
  String tempTopic, humTopic;          // where the outdoor readings come from
  uint16_t kwZero;      // power reading with the fan off
  float kwDiv;          // power reading per kW; 0 = not calibrated, no kW
};

extern Settings S;

void begin();
void save();

// The last state the fan was told (kept only while "resume" is on), for the resume option.
struct Last { uint8_t run; uint8_t speed; };
Last loadLast();
void saveLast(uint8_t run, uint8_t speed);

bool validPin(int pin);          // a pin that may drive the relay / PWM
bool validPins(int relay, int pwm);
bool validId(const String &s);   // letters, digits, - and _ (1..23)

}  // namespace settings
