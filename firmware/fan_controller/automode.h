// The automatic modes (warming, cooling, drying), decided here from the outdoor readings on MQTT.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace automode {

void loop();
void publishState();                                       // state/mode, state/triggertemp, ...
// "mode", "triggertemp", "dryingspdfactor", "minspddrying", "maxspddrying" (the cmd2 topics).
// Returns false if there is no such setting.
bool set(const char *what, float value);

void outdoorTemp(float c);
void outdoorHumidity(float rh);

// Someone switched the fan or set its speed by hand: if that goes against the mode, the mode
// becomes Manual, so a stop stays a stop.
void stoppedElsewhere();          // the inverter stopped by itself or at its keypad: no mode may start it again
void runByHand(int v);
void speedByHand(int pct);

const char *note();                                        // for the Status page
bool haveTemp();
bool haveHum();
float temp();
float hum();

}  // namespace automode
