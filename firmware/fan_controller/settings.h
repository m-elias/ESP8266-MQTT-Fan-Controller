// The fan controller's settings (flash namespaces "fan" and "fanst"). Wi-Fi, the device name and
// the admin password are the shared web UI's. A factory reset erases these too (WEBUI_APP_NAMESPACES).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace settings {

struct Settings {
  String name;          // friendly name, the topics' name: farm/fans/<name>/... ("" = the device ID)
  String host;          // the broker (built in, unless the page overrides it)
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
void save();         // the fan settings
void saveBroker();   // the broker, as the page set it

// The last state the fan was told (kept only while "resume" is on), for the resume option.
struct Last { uint8_t run; uint8_t speed; };
Last loadLast();
void saveLast(uint8_t run, uint8_t speed);

bool validPin(int pin);          // a pin that may drive the relay / PWM
bool validId(const String &s);   // letters, digits, - and _ (1..23): a name

// The device's own ID from the end of its MAC: "fan-3b02". The MQTT client ID and the network
// name (fan-3b02.local); never changes. mac4() is the "3b02".
const char *deviceId();
const char *mac4();
// The name in the topics: the friendly name, or the device ID until it has one.
const char *topicName();
bool setName(const String &name);   // "" clears it; false if not a valid name. Saved.
bool brokerOverridden();            // the page saved its own broker
void brokerDefaults();              // back to the built-in broker (saved)

}  // namespace settings
