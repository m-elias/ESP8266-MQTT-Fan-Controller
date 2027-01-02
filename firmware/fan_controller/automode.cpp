// SPDX-License-Identifier: GPL-3.0-or-later
#include "automode.h"
#include "board.h"
#include "fan.h"
#include "fan_logic.h"
#include "mqtt.h"
#include "settings.h"
#include "src/webui/devlog.h"

namespace automode {

using settings::S;

static const uint32_t STALE_MS = 30UL * 60 * 1000;   // readings older than this don't count
static const uint32_t EVERY_MS = 10000;
static float tC = 0, rh = 0;
static uint32_t tAt = 0, rhAt = 0;                   // millis() of the last reading, 0 = none
static uint32_t lastRun = 0;

static bool fresh(uint32_t at) { return at && millis() - at < STALE_MS; }
bool haveTemp() { return fresh(tAt); }
bool haveHum() { return fresh(rhAt); }
float temp() { return tC; }
float hum() { return rh; }
void outdoorTemp(float c) { if (c > -60 && c < 60) { tC = c; tAt = millis() | 1; } }
void outdoorHumidity(float h) { if (h >= 0 && h <= 100) { rh = h; rhAt = millis() | 1; } }

static void pubNum(const char *sub, float v) {
  char b[12];
  if (v == (int)v) snprintf(b, sizeof b, "%d", (int)v);
  else dtostrf(v, 1, 1, b);
  mqtt::pub(sub, b);
}

void publishState() {
  static const char *const names[] = {"mode", "triggertemp", "dryingspdfactor", "minspddrying", "maxspddrying"};
  const float v[] = {(float)S.mode, S.trigger, (float)S.dryFactor, (float)S.dryMin, (float)S.dryMax};
  for (int i = 0; i < 5; i++) {
    char t[28];
    snprintf(t, sizeof t, "state/%s", names[i]);
    pubNum(t, v[i]);
  }
}

bool set(const char *what, float v) {
  const settings::Settings &o = S;
  const uint8_t m = o.mode, f = o.dryFactor, lo = o.dryMin, hi = o.dryMax;
  const float t = o.trigger;
  const char *state;
  float now;
  if (!strcmp(what, "mode")) {
    if (v < 0 || v > 3) return true;                   // 255 = "-" on the old phone panel: no change
    S.mode = v == fanlogic::DRYING && !FAN_HAS_SPEED ? 0 : (uint8_t)v;
    state = "state/mode"; now = S.mode;
    lastRun = millis() - EVERY_MS;                     // act on it right away
  }
  else if (!strcmp(what, "triggertemp"))     { S.trigger = constrain(v, -40.0f, 50.0f); state = "state/triggertemp"; now = S.trigger; }
  else if (!strcmp(what, "dryingspdfactor")) { S.dryFactor = constrain(v, 0.0f, 100.0f); state = "state/dryingspdfactor"; now = S.dryFactor; }
  else if (!strcmp(what, "minspddrying"))    { S.dryMin = constrain(v, 0.0f, 100.0f); state = "state/minspddrying"; now = S.dryMin; }
  else if (!strcmp(what, "maxspddrying"))    { S.dryMax = constrain(v, 0.0f, 100.0f); state = "state/maxspddrying"; now = S.dryMax; }
  else return false;
  if (m != S.mode || f != S.dryFactor || lo != S.dryMin || hi != S.dryMax || t != S.trigger) settings::save();
  pubNum(state, now);
  return true;
}

static void toManual(const char *why = "switched by hand") {
  char b[64]; snprintf(b, sizeof b, "%s: the mode is now manual", why);
  devlog::add("fan", b);
  set("mode", 0);
  mqtt::pub("cmd2/mode", "0");
}
void stoppedElsewhere() { if (S.mode == fanlogic::WARMING || S.mode == fanlogic::COOLING) toManual("the inverter stopped"); }
void runByHand(int v) {
  if ((S.mode == fanlogic::WARMING || S.mode == fanlogic::COOLING) && v <= 1 && (v == 1) != fan::commandedOn()) toManual();
  else if (S.mode == fanlogic::DRYING && v == 0 && fan::commandedOn()) toManual();
}
void speedByHand(int pct) { if (S.mode == fanlogic::DRYING && pct != fan::state().speed) toManual(); }

const char *note() {
  if (S.mode == fanlogic::MANUAL) return "";
  if (!mqtt::connected()) return "Holding: no MQTT connection";
  if (!haveTemp()) return "Holding: no outdoor temperature";
  if (S.mode == fanlogic::DRYING && !haveHum()) return "Holding: no outdoor humidity";
  return "Deciding from the outdoor readings";
}

void loop() {
  if (!settings::wired() || fan::changingWiring()) return;
  if (S.mode == fanlogic::MANUAL || millis() - lastRun < EVERY_MS) return;
  // Only with the broker there: what it holds must stay what the fan is doing.
  if (!mqtt::connected() || mqtt::catchingUp() || !haveTemp()) return;
  lastRun = millis();
  if (S.mode == fanlogic::DRYING) {
    if (!haveHum()) return;
    const int sp = fanlogic::dryingSpeed(fanlogic::dryingCapacity(tC, rh), S.dryFactor, S.dryMin, S.dryMax);
    const int was = fan::state().speed;
    if (sp == was || (abs(sp - was) < 2 && sp != S.dryMin && sp != S.dryMax)) return;
    fan::cmdSpeed(sp);
    pubNum("cmd/speed", sp);
    return;
  }
  const bool on = fan::commandedOn(), want = fanlogic::wantRun(S.mode, on, tC, S.trigger);
  if (want == on) return;
  char b[80];
  snprintf(b, sizeof b, "%s: %s at %.1f C outside, trigger %.1f", S.mode == fanlogic::COOLING ? "cooling" : "warming",
           want ? "start" : "stop", tC, S.trigger);
  devlog::add("fan", b);
  fan::cmdRun(want ? 1 : 0);
  mqtt::pub("cmd/run", want ? "1" : "0");
}

}  // namespace automode
