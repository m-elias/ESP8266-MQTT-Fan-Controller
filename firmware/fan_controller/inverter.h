// The data link (Modbus over RS485) to a Chinese inverter: CNWeiken WK600D / 9600 series, ZUKED HE100/200.
// It only carries: what the fan does with what it hears is in fan.cpp.
//   NodeMCU   D4 -> DI (TXD)   D7 <- RO (RXD)   D5 -> DE and RE, if the module has them   3V3, GND
// (Not D8: a pull-up on the module would keep the board from starting.) While it's in use nothing is
// printed on the USB serial port: its receiver listens on D7.
// The inverter must have P0-02 = 2 (commands) and P0-03 = 9 (speed) over the link; the rest of its
// communication settings (PD-..) as they come from the factory: 9600 baud, address 1.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace inverter {

struct Status {
  bool link;              // it answers
  uint16_t heard;         // counts every reading of `running`; 0 = none since the board started
  bool running;
  uint8_t fault;          // its own number (the display's Err..), 0 = none
  uint16_t faultHeard;    // counts every reading of `fault`
  uint16_t checks;        // counts answers to checkRestarted()
  bool restarted;         // ... it has been off since the last call of that
  float hz, volts, amps, kw;
};

void begin();             // takes over the serial port
void loop();
const Status &status();
String text();            // for the web page

// What it should do: repeated until it has been heard.
enum Order : uint8_t { NOTHING, RUN, STOP, RESET };
void order(Order o);
Order pending();          // not yet confirmed by the inverter
void checkRestarted();    // has its power been off? (then it has forgotten the no-contact stop, which only its memory holds)
void guardChanged();      // settings::S.noContact
void speed(int perMyriad);   // 0..10000 = 0..its maximum frequency. Nothing is sent before the first call.
const char *faultText(uint8_t fault);

}  // namespace inverter
