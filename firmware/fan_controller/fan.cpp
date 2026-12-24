// SPDX-License-Identifier: GPL-3.0-or-later
#include "fan.h"
#include "fan_logic.h"
#include "settings.h"
#include "mqtt.h"
#include "board.h"

namespace fan {

using settings::S;

static bool relayOn = false;
static bool commanded = false;
static bool lockActive = false;          // the relay may not switch on yet
static uint32_t lockStart = 0, lockLen = 0;
static int speedCmd = 0, pwmCmd = 0;
static bool resumeDone = false;
static bool lastDirty = false;
static uint32_t lastDirtyAt = 0;
static uint32_t ledAt = 0;

static void setRelayPin(bool on) { digitalWrite(S.relayPin, on == S.relayHigh ? HIGH : LOW); relayOn = on; }

static void pubInt(const char *sub, int v) {
  char b[12]; itoa(v, b, 10); mqtt::pub(sub, b);
}

static void pubRun() { char b[2] = {(char)('0' + fanlogic::runState(relayOn, commanded)), 0}; mqtt::pub("state/run", b); }

static void markLast() { if (S.resume) { lastDirty = true; lastDirtyAt = millis(); } }

// PWM pin output for a value 0..1023
static void writePwm(int v) {
  if (!FAN_HAS_SPEED) return;
  if (S.pwmType == 0) {                    // frequency: value*2 Hz at 50 %, the inverter divides by 20
    if (v == 0) analogWrite(S.pwmPin, 0);
    else { analogWriteFreq(v * 2); analogWrite(S.pwmPin, 511); }
  } else {                                 // analog: duty cycle
    analogWriteFreq(1000);
    analogWrite(S.pwmPin, S.pwmHigh ? v : 1023 - v);
  }
}

static void setPwm(int v) {
  pwmCmd = constrain(v, 0, (int)S.pwmMax);
  writePwm(pwmCmd);
  pubInt("state/pwm", pwmCmd);
}

// the speed in %, converted, goes to the output and (as before) to cmd/pwm for anything that watches it
static void applySpeed(bool publishCmd) {
  const int pwm = fanlogic::speedToPwm(speedCmd, S.pwmMax);
  setPwm(pwm);
  if (publishCmd) pubInt("cmd/pwm", pwm);
}

// the board's "commanded to run" LED (on when Low), if it has one
static void cmdLed(bool on) { if (FAN_CMD_LED_PIN >= 0) digitalWrite(FAN_CMD_LED_PIN, on ? LOW : HIGH); }

void begin() {
  analogWriteRange(1023);
  analogWriteFreq(1000);
  pinMode(S.relayPin, OUTPUT);
  if (FAN_HAS_SPEED) pinMode(S.pwmPin, OUTPUT);
  if (FAN_STATUS_LED_PIN >= 0) { pinMode(FAN_STATUS_LED_PIN, OUTPUT); digitalWrite(FAN_STATUS_LED_PIN, HIGH); }
  if (FAN_CMD_LED_PIN >= 0) pinMode(FAN_CMD_LED_PIN, OUTPUT);
  cmdLed(false);
  setRelayPin(false);
  writePwm(0);
  // after a power failure the fan waits the full delay before it may start
  lockActive = true; lockStart = millis(); lockLen = (uint32_t)S.onDelay * 1000UL;
  if (lockLen < fanlogic::MIN_OFF_MS) lockLen = fanlogic::MIN_OFF_MS;
}

State state() {
  State s;
  s.run = fanlogic::runState(relayOn, commanded);
  s.speed = speedCmd;
  s.pwm = pwmCmd;
  if (relayOn) s.waitS = fanlogic::lockoutMs(pwmCmd, S.pwmMax, (uint32_t)S.onDelay * 1000UL) / 1000;
  else if (lockActive) { const uint32_t e = millis() - lockStart; s.waitS = e >= lockLen ? 0 : (lockLen - e + 999) / 1000; }
  else s.waitS = 0;
  return s;
}

bool commandedOn() { return commanded; }

void cmdRun(int v) {
  if (v == 0) {
    if (relayOn) {                       // switching a running fan off: the delay before it may start again
      lockStart = millis();
      lockLen = fanlogic::lockoutMs(pwmCmd, S.pwmMax, (uint32_t)S.onDelay * 1000UL);
      lockActive = true;
    }
    commanded = false;
    setRelayPin(false);
    cmdLed(false);
    markLast();
  } else if (v == 1) {
    commanded = true;                    // loop() switches the relay on once the delay is over
    cmdLed(true);
    markLast();
  }
  pubRun();
}

void cmdSpeed(int pct) {
  speedCmd = constrain(pct, 0, 100);
  pubInt("state/speed", speedCmd);
  applySpeed(true);
  markLast();
}

void cmdPwm(int v) { setPwm(v); }

void cmdPwmType(int t) {
  const uint8_t nt = t ? 1 : 0;
  if (nt != S.pwmType) { if (FAN_HAS_SPEED) analogWrite(S.pwmPin, 0); S.pwmType = nt; settings::save(); }
  pubInt("state/pwmtype", S.pwmType);
  applySpeed(true);
}

void cmdPwmMax(int v) {
  v = constrain(v, 0, 1023);
  if (v != S.pwmMax) { S.pwmMax = v; settings::save(); }
  pubInt("state/pwmmax", S.pwmMax);
  applySpeed(true);
}

void cmdOnDelay(int s) {
  s = constrain(s, 5, 120);
  if (s != S.onDelay) { S.onDelay = s; settings::save(); }
  pubInt("state/ondelay", S.onDelay);
}

void publishState() {
  pubRun();
  pubInt("state/speed", speedCmd);
  pubInt("state/pwm", pwmCmd);
  pubInt("state/pwmtype", S.pwmType);
  pubInt("state/pwmmax", S.pwmMax);
  pubInt("state/ondelay", S.onDelay);
}

void settingsChanged() {
  if (S.pwmMax < pwmCmd) pwmCmd = S.pwmMax;
  applySpeed(true);
  pubInt("state/pwmtype", S.pwmType);
  pubInt("state/pwmmax", S.pwmMax);
  pubInt("state/ondelay", S.onDelay);
}

void loop() {
  const uint32_t now = millis();
  if (lockActive && now - lockStart >= lockLen) lockActive = false;
  if (commanded && !relayOn && !lockActive) {
    setRelayPin(true);
    pubRun();
  }

  // Optional: after a restart with no broker, carry on with the last state.
  if (!resumeDone && (mqtt::everConnected() || !S.resume)) resumeDone = true;
  if (!resumeDone && fanlogic::resumeDue(S.resume, mqtt::everConnected(), now, S.resumeAfter)) {
    resumeDone = true;
    const settings::Last l = settings::loadLast();
    Serial.printf("\r\nNo MQTT after %u s: resuming the last state (%s, %u %%)", (unsigned)S.resumeAfter, l.run ? "run" : "stopped", l.speed);
    if (l.run) { cmdSpeed(l.speed); cmdRun(1); }
  }

  if (lastDirty && now - lastDirtyAt > 5000) {   // keep flash writes few: once the commands have settled
    lastDirty = false;
    settings::saveLast(commanded ? 1 : 0, speedCmd);
  }

  if (FAN_STATUS_LED_PIN >= 0 && now - ledAt >= 2000) { ledAt = now; digitalWrite(FAN_STATUS_LED_PIN, !digitalRead(FAN_STATUS_LED_PIN)); }
}

}  // namespace fan
