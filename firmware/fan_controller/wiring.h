// The ways an inverter is connected to the board: one choice sets the pins, their direction and the
// kind of speed signal (config/wiring, the web page or Home Assistant). Nothing is driven until one
// is chosen: on some boards these pins are inputs, or switch the fan on when Low.
// The numbers are kept by the units and the broker: add at the end, never renumber.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

namespace wiring {

struct Package {
  const char *name;       // in Home Assistant's and the page's drop-down
  uint8_t runPin;
  bool runHigh;           // High = run
  uint8_t speedPin;
  uint8_t speedType;      // 0 = pulses, 1 = analog (PWM duty)
  uint16_t speedMax;      // the output at 100 % speed: 600 = 1200 Hz (60 Hz at the inverter), 1023 = always on
  bool modbus;            // no outputs: a data link (inverter.h). 1023 = the inverter's maximum frequency
};

static const uint8_t NONE = 255;
static const Package LIST[] = {
  {"Not chosen",                                  NONE, true,  NONE, 0, 600, false},
  {"Run D6, speed D7 as pulses",                  12,   true,  13,   0, 600, false},
  {"Run D6, speed D7 as analog",                  12,   true,  13,   1, 1023, false},
  {"Run D5 (on when Low), speed D6 as pulses",    14,   false, 12,   0, 600, false},
  {"Modbus (RS485) to a Chinese inverter",        NONE, true,  NONE, 1, 1023, true},
};
static const uint8_t COUNT = sizeof LIST / sizeof LIST[0];

}  // namespace wiring
