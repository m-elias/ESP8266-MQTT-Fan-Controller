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

// The highest PWM value the running fan had in the last while (the start delay, to one part in
// twelve more): a fan slowed down just before it's switched off is still turning faster than its
// last speed says.
struct RecentMax {
  static const uint8_t PARTS = 13;
  int most[PARTS];
  uint8_t at;
  uint32_t since;
  void start(uint32_t now) { for (uint8_t i = 0; i < PARTS; i++) most[i] = 0; at = 0; since = now; }
  void add(int pwm, uint32_t now, uint32_t windowMs) {
    const uint32_t part = windowMs < 12 ? 1 : windowMs / 12;
    if (now - since >= part * PARTS) start(now);       // nothing noted for longer than the window
    while (now - since >= part) { since += part; at = (at + 1) % PARTS; most[at] = 0; }
    if (pwm > most[at]) most[at] = pwm;
  }
  int get(int pwm) const { for (uint8_t i = 0; i < PARTS; i++) if (most[i] > pwm) pwm = most[i]; return pwm; }
};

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

// ---- automatic modes ----
enum Mode : uint8_t { MANUAL = 0, WARMING = 1, COOLING = 2, DRYING = 3 };   // cmd2/mode, as before

// Warming runs the fan while it's warmer outside than the trigger, cooling while it's colder,
// with half a degree each way so it doesn't switch back and forth.
inline bool wantRun(uint8_t mode, bool on, float outC, float triggerC) {
  if (mode == WARMING) return outC > triggerC + (on ? -0.5f : 0.5f);
  if (mode == COOLING) return outC < triggerC + (on ? 0.5f : -0.5f);
  return on;
}

// How much more water the outside air could take up, g/m3.
inline float dryingCapacity(float c, float rh) {
  const float most = 5.02f + 0.323f * c + 0.00818f * c * c + 0.000312f * c * c * c;
  const float left = most * (1.0f - rh / 100.0f);
  return left > 0 ? left : 0;
}
inline int dryingSpeed(float capacity, int factor, int minPct, int maxPct) {
  int v = (int)(capacity * factor + 0.5f);
  if (v > maxPct) v = maxPct;
  if (v < minPct) v = minPct;
  return v;
}

}  // namespace fanlogic
