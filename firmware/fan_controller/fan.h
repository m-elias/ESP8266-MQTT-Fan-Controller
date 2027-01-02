// The fan: a relay (with an off-to-on delay) and a PWM / frequency output for the inverter.
// Commands come from MQTT or the web page; both call the same functions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace fan {

struct State {
  uint8_t run;        // 0 stopped, 1 running, 2 waiting for the delay
  int speed;          // % (last speed command)
  int pwm;            // the value on the PWM pin
  uint32_t waitS;     // seconds until the relay may switch on; while running, the delay that applies after a stop
};

void begin();        // pins, outputs safe (off), or as before a firmware restart (RTC). Only at boot.
void loop();         // the delay timer, resume option, LEDs
State state();
bool commandedOn();  // told to run (running, or waiting for the delay)

// Commands. value as the old sketch read it (see fanlogic::payloadNumber).
void cmdRun(int v);          // 0 stop, 1 run, anything else: report the state
void cmdSpeed(int pct);      // 0..100 %
void cmdPwm(int v);          // straight to the output, 0..pwmMax
void cmdPwmMax(int v);       // 0..1023
void cmdOnDelay(int s);      // 5..120 s

// Publish the state topics (not the cmd ones: those are the broker's to hold), e.g. after connecting.
void publishState();

// Another inverter connection (wiring.h). Only with the fan stopped; it lets go of the outputs and
// restarts the board, which comes up stopped. Returns what is wrong, or null (changed, or the same).
const char *changeWiring(int w, bool keepMax = false);
bool changingWiring();       // ... about to restart

}  // namespace fan
