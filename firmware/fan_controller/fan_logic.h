// The fan's rules, with no hardware in them (so they can be tested on a computer).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <math.h>

namespace fanlogic {

const uint32_t MIN_OFF_MS = 5000;   // the relay never switches on again sooner than this after switching off

// Speed in % to the PWM value (0..pwmMax).
inline int speedToPwm(int speedPct, int pwmMax) {
  if (speedPct < 0) speedPct = 0;
  if (speedPct > 100) speedPct = 100;
  return (int)((long)speedPct * pwmMax / 100);
}

// How long the relay waits after switching off, before it may switch on: the on-delay at full
// speed, less at lower speeds (the inverter takes less time to stop), never under 5 s.
inline uint32_t lockoutMs(int pwm, int pwmMax, uint32_t onDelayMs) {
  if (pwmMax <= 0 || pwm <= 0) return MIN_OFF_MS;
  if (pwm > pwmMax) pwm = pwmMax;
  const uint32_t scaled = (uint32_t)(sqrtf((float)pwm) * (float)onDelayMs / sqrtf((float)pwmMax));
  return scaled < MIN_OFF_MS ? MIN_OFF_MS : scaled;
}

// 0 = stopped, 1 = running, 2 = told to run, waiting for the relay's delay.
inline uint8_t runState(bool relayOn, bool commandedOn) { return relayOn ? 1 : (commandedOn ? 2 : 0); }

// After a restart with no MQTT connection yet: is it time to carry on with the last state?
inline bool resumeDue(bool enabled, bool everConnected, uint32_t uptimeMs, uint32_t afterSec) {
  return enabled && !everConnected && uptimeMs >= afterSec * 1000UL;
}

// "12 34 56": digits only, as the old sketch read a payload ("75", "1", "75%" all mean what you'd think).
inline int payloadNumber(const unsigned char *p, unsigned int len) {
  long v = 0;
  for (unsigned int i = 0; i < len; i++)
    if (p[i] >= '0' && p[i] <= '9') { v = v * 10 + (p[i] - '0'); if (v > 100000) v = 100000; }
  return (int)v;
}

}  // namespace fanlogic
