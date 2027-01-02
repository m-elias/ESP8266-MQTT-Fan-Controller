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
  uint16_t pwmMax;      // 0..1023: the PWM value at 100 % speed
  uint8_t onDelay;      // seconds: relay off -> on at full speed (5..120)
  bool resume;          // after a power failure, carry on with the last state once the start delay is over
  uint8_t wiring;       // the inverter connection (wiring.h); 0 = not chosen. Sets the next four, at start-up only.
  uint8_t relayPin, pwmPin;
  bool relayHigh;
  uint8_t pwmType;      // 0 = frequency out, 1 = analog (duty) out
  bool ha;              // announce this fan to Home Assistant
  uint8_t mode;         // fanlogic::Mode
  float trigger;        // warming / cooling: outdoor temperature, C
  uint8_t dryFactor, dryMin, dryMax;   // drying: speed = drying capacity x factor, within min..max %
  String tempTopic, humTopic;          // where the outdoor readings come from
  uint8_t noContact;    // Modbus: the inverter stops by itself after this many seconds without the board; 0 = never
  uint16_t kwZero;      // power reading with the fan off
  float kwDiv;          // power reading per kW; 0 = not calibrated, no kW
};

extern Settings S;

void begin();
void save();         // the fan settings
void saveBroker();   // the broker, as the page set it

// The last state the fan was told, for the resume option.
struct Last { uint8_t run; uint8_t speed; };
Last loadLast();
void saveLast(uint8_t run, uint8_t speed);

// The inverter connection. A new one is used from the next start; with it the fan is saved as
// stopped and on manual, and newWiring() stays true until the broker holds that too (mqtt.cpp).
bool wired();                    // the board knows which pins to drive, or that it is Modbus
bool modbus();
void saveWiring(uint8_t w, bool keepMax);   // keepMax: pwmMax is already the one for it
bool newWiring();
void wiringKnown();
void keepOwn();                  // the fan was started or stopped at the inverter: the same, until the broker holds it

bool validId(const String &s);   // letters, digits, - and _ (1..23): a name

// The device's own ID from the end of its MAC: "fan-3b02". The MQTT client ID and the network
// name (fan-3b02.local); never changes. mac4() is the "3b02".
const char *deviceId();
const char *mac4();
// The name in the topics: the friendly name, or the device ID until it has one.
const char *topicName();
bool setName(const String &name, bool byPage = false);   // "" clears it; false if not a valid name. Saved.

// What a rename still has to do on the broker, kept in flash until it is done (mqtt.cpp).
enum NewName : uint8_t {
  NN_NEW = 1,        // the name in use is new: its topics have yet to be taken into use
  NN_UNNAMED = 2,    // ... and the unit had no name before
  NN_PAGE = 4,       // ... it was set on the page: the broker has yet to hear it
  NN_CARRY = 8,      // ... the unit's settings are being written there
};
uint8_t newName();
void setNewName(uint8_t flags);     // 0 = done
String oldName();                   // a former name (or the device ID) whose messages are still on the broker, or ""
void forgetOldName(const String &name);
bool brokerOverridden();            // the page saved its own broker
void brokerDefaults();              // back to the built-in broker (saved)

}  // namespace settings
