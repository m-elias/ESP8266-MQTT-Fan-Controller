// SPDX-License-Identifier: GPL-3.0-or-later
#include "fan.h"
#include "fan_logic.h"
#include "settings.h"
#include "mqtt.h"
#include "board.h"
#include "wiring.h"
#include "inverter.h"
#include "automode.h"
#include "src/webui/devlog.h"
#include "src/webui/ota.h"
#include "src/webui/restarts.h"
extern "C" {
#include <user_interface.h>   // rst_info, REASON_*
}

namespace fan {

using settings::S;

static bool relayOn = false;
static bool commanded = false;
static bool lockActive = false;          // the relay may not switch on yet
static uint32_t lockStart = 0, lockLen = 0;
static int speedCmd = 0, pwmCmd = 0;
static fanlogic::RecentMax recent;       // how fast the fan has been running lately
static bool resuming = false;            // about to start from the state saved before a power failure
static bool lastDirty = false;
static uint32_t lastDirtyAt = 0;
static uint32_t ledAt = 0;
static bool changing = false;            // another inverter connection is saved: nothing may start before the restart

// Over Modbus only (loopModbus()):
static bool judged = false;              // the first answer since the board started has been acted on
static bool stopKnown = false;           // the last thing the fan was told, as far as the board knows, was stop
static bool wasStopped = false;          // heard stopped since the last stop
static bool starting = false;            // told to run, not heard running yet
static bool stopLate = false;            // told to stop while it didn't answer: when it stopped isn't known
static bool speedKnown = false;          // until then the speed is left as the inverter has it
static bool away = false;                // it hasn't answered since it was last heard
static bool stopSeen = false;            // stopped by itself: waiting for its fault reading
static uint16_t heard = 0, stopFaults = 0, stopChecks = 0;
static uint32_t startAt = 0;
static uint32_t againAt = 0; static uint8_t again = 0;      // restarts after a fault, this hour

static uint32_t onDelayMs() { return (uint32_t)S.onDelay * 1000UL; }
static void noteSpeed() { if (relayOn) recent.add(pwmCmd, millis(), onDelayMs()); }
// (without a speed output it always stops from full speed)
static uint32_t offDelayMs() { return !FAN_HAS_SPEED ? max(onDelayMs(), fanlogic::MIN_OFF_MS) : fanlogic::lockoutMs(recent.get(pwmCmd), S.pwmMax, onDelayMs()); }

static void setRelayPin(bool on) {
  if (!settings::wired()) return;
  if (!settings::modbus()) digitalWrite(S.relayPin, on == S.relayHigh ? HIGH : LOW);
  if (on && !relayOn) recent.start(millis());
  relayOn = on;
}

// What the fan is doing, kept in the RTC memory (it survives a restart, not a power cut), so the
// fan carries on after a restart: at once if the relay's output never dropped, else after the
// full start delay. After power-on or the reset pin the state saved in flash decides.
struct Rtc { uint32_t magic; uint8_t run, relay, speed, pin; uint32_t check; };
static const uint32_t RTC_WORD = 64;            // after the restart record (words 32-45)
static const uint32_t RTC_MAGIC = 0x46414E32;   // "FAN2"
static uint32_t rtcSum(const Rtc &r) { return (r.magic ^ (r.run | r.relay << 8 | r.speed << 16 | (uint32_t)r.pin << 24)) * 2654435761u; }
static void rtcSave() {
  Rtc r = { RTC_MAGIC, (uint8_t)(commanded ? 1 : 0), (uint8_t)((relayOn ? 1 : 0) | (S.relayHigh ? 2 : 0)), (uint8_t)speedCmd, S.relayPin, 0 };
  r.check = rtcSum(r);
  ESP.rtcUserMemoryWrite(RTC_WORD, (uint32_t *)&r, sizeof r);
}
static bool rtcLoad(Rtc &r) {
  return ESP.rtcUserMemoryRead(RTC_WORD, (uint32_t *)&r, sizeof r) && r.magic == RTC_MAGIC && r.check == rtcSum(r) && r.speed <= 100;
}

// The relay's output through a restart. The chip's own restarts (ours, a crash, the software
// watchdog) leave the pins driving; then the Arduino core makes every pin an input, which would
// drop the relay until begin(). resetPins() below replaces that step and leaves the relay's pin
// alone, but only if the chip's registers show it is still driven on as we left it. Any reset
// that let go of the pin, however briefly, also cleared those registers, and nothing before this
// puts them back. So: still set = never dropped; anything else = it dropped, and counts as a stop.
static int8_t heldPin = -1;                     // the relay's pin, if it was still on
static bool relayGpio(uint8_t pin) {
  static const uint8_t pins[] = FAN_PINS;
  for (uint8_t p : pins) if (p == pin) return true;
  return false;
}
static bool stillDriven(uint8_t pin, bool high) {
  const uint32_t bit = 1UL << pin;
  return (GPE & bit) && (GPF(pin) & GPFFS(7)) == GPFFS(GPFFS_GPIO(pin)) && !!(GPO & bit) == high && !!(GPI & bit) == high;
}
static void earlyPins() {                       // before setup(), before the constructors: no objects, no files
  // (the SDK counts from 64 words lower than ESP.rtcUserMemoryRead() does)
  Rtc r;
  heldPin = -1;
  if (system_rtc_mem_read(64 + RTC_WORD, &r, sizeof r) && r.magic == RTC_MAGIC && r.check == rtcSum(r) && (r.relay & 1) &&
      relayGpio(r.pin) && stillDriven(r.pin, r.relay & 2))
    heldPin = r.pin;
  for (uint8_t i = 0; i <= 16; i++)
    if (i != heldPin && (i < 6 || i > 11)) pinMode(i, INPUT);      // 6-11: the flash chip's
  // A relay on the board itself: off now, not once the settings are read (the ESP-01's is on until then).
  if (FAN_FIXED_WIRING && heldPin < 0) {
    digitalWrite(FAN_DEFAULT_RELAY_PIN, FAN_DEFAULT_RELAY_HIGH ? LOW : HIGH);
    pinMode(FAN_DEFAULT_RELAY_PIN, OUTPUT);
  }
}

static void pubInt(const char *sub, int v) {
  char b[12]; itoa(v, b, 10); mqtt::pub(sub, b);
}

// Over Modbus a stop only counts once the inverter can have heard it.
static bool stopUnheard() { return settings::modbus() && !commanded && inverter::pending() == inverter::STOP && !inverter::status().link; }
static void stopModbus() {
  if (wasStopped && !relayOn && !starting && inverter::status().link) return;      // it is: nothing to send
  if (starting) relayOn = true;            // may have started: the start delay counts from now
  starting = wasStopped = stopSeen = false;
  stopKnown = true;
  if (!inverter::status().link) stopLate = true;
  inverter::order(inverter::STOP);
}
static uint8_t runNow() { return fanlogic::runState(relayOn || stopUnheard(), commanded); }
static void pubRun() { char b[2] = {(char)('0' + runNow()), 0}; mqtt::pub("state/run", b); }

static void markLast() { rtcSave(); lastDirty = true; lastDirtyAt = millis(); }

// PWM pin output for a value 0..1023
static void writePwm(int v) {
  if (!FAN_HAS_SPEED || !settings::wired() || changing) return;
  if (settings::modbus()) { if (speedKnown) inverter::speed((long)v * 10000 / 1023); return; }
  if (S.pwmType == 0) {                    // frequency: value*2 Hz at 50 %, the inverter divides by 20
    if (v == 0) analogWrite(S.pwmPin, 0);
    else { analogWriteFreq(v * 2); analogWrite(S.pwmPin, 511); }
  } else {                                 // analog: duty cycle
    analogWriteFreq(1000);
    analogWrite(S.pwmPin, v);
  }
}

static void setPwm(int v) {
  noteSpeed();                             // the speed it had until now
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

// the board's "commanded to run" LED (on when Low), if it has one (Modbus uses its pin)
static void cmdLed(bool on) { if (FAN_CMD_LED_PIN >= 0 && !settings::modbus()) digitalWrite(FAN_CMD_LED_PIN, on ? LOW : HIGH); }

static void beginModbus(bool was, const Rtc &r);
static void loopModbus();

void begin() {
  analogWriteRange(1023);
  analogWriteFreq(1000);
  const rst_info *ri = ESP.getResetInfoPtr();
  const uint8_t why = ri ? (uint8_t)ri->reason : (uint8_t)REASON_DEFAULT_RST;
  Rtc r;
  const bool was = rtcLoad(r) && why != REASON_DEFAULT_RST && why != REASON_EXT_SYS_RST && why != REASON_DEEP_SLEEP_AWAKE;
  if (settings::modbus()) { beginModbus(was, r); return; }
  // On only if it never went off (written before pinMode(), so it doesn't drop here either).
  const bool keepRelay = was && r.run && (r.relay & 1) && heldPin == S.relayPin && !!(r.relay & 2) == S.relayHigh;
  if (heldPin >= 0 && heldPin != S.relayPin) pinMode(heldPin, INPUT);   // the wiring was changed: let go of the old pin
  setRelayPin(keepRelay);
  if (settings::wired()) {                 // else every pin stays an input, as earlyPins() left it
    pinMode(S.relayPin, OUTPUT);
    if (FAN_HAS_SPEED) pinMode(S.pwmPin, OUTPUT);
  } else devlog::add("fan", "no inverter connection chosen yet: the fan can't be run");
  if (FAN_STATUS_LED_PIN >= 0) { pinMode(FAN_STATUS_LED_PIN, OUTPUT); digitalWrite(FAN_STATUS_LED_PIN, HIGH); }
  if (FAN_CMD_LED_PIN >= 0) pinMode(FAN_CMD_LED_PIN, OUTPUT);
  cmdLed(false);
  writePwm(0);
  // after a power failure the fan waits the full delay before it may start
  lockActive = !keepRelay; lockStart = millis(); lockLen = (uint32_t)S.onDelay * 1000UL;
  if (lockLen < fanlogic::MIN_OFF_MS) lockLen = fanlogic::MIN_OFF_MS;
  if (!settings::wired()) {
    // nothing to carry on with
  } else if (was && r.run) {                      // carry on: the speed now, the relay at once or after its delay
    commanded = true;
    speedCmd = r.speed;
    pwmCmd = fanlogic::speedToPwm(speedCmd, S.pwmMax);
    writePwm(pwmCmd);
    cmdLed(true);
    char b[80];
    if (keepRelay) snprintf(b, sizeof b, "run output held through the restart: still running at %d %%", speedCmd);
    else snprintf(b, sizeof b, "run output dropped in the restart: starting at %d %% in %lu s", speedCmd, (unsigned long)(lockLen / 1000));
    devlog::add("fan", b);
  } else if (!was && S.resume) {           // after a power failure: as it was before, with or without MQTT
    const settings::Last l = settings::loadLast();
    if (l.run) {
      commanded = resuming = true;
      speedCmd = l.speed;
      pwmCmd = fanlogic::speedToPwm(speedCmd, S.pwmMax);
      writePwm(pwmCmd);
      cmdLed(true);
      char b[80];
      snprintf(b, sizeof b, "was running before the power went: starting at %d %% in %lu s", speedCmd, (unsigned long)(lockLen / 1000));
      devlog::add("fan", b);
    }
  }
  rtcSave();
}

State state() {
  State s;
  s.run = runNow();
  s.speed = speedCmd;
  s.pwm = pwmCmd;
  if (relayOn) s.waitS = offDelayMs() / 1000;
  else if (lockActive) { const uint32_t e = millis() - lockStart; s.waitS = e >= lockLen ? 0 : (lockLen - e + 999) / 1000; }
  else s.waitS = 0;
  return s;
}

bool commandedOn() { return commanded; }

void cmdRun(int v) {
  if (v == 0 || v == 1) resuming = false;  // a command, now or kept by the broker, counts for more
  if (v == 0) {
    if (settings::modbus()) stopModbus();
    if (relayOn) {                       // switching a running fan off: the delay before it may start again
      lockStart = millis();
      noteSpeed();
      lockLen = offDelayMs();
      lockActive = true;
    }
    commanded = false;
    setRelayPin(false);
    cmdLed(false);
    markLast();
  } else if (v == 1 && settings::wired() && !changing) {
    // It can't have heard the stop: that's off, and the fan goes on if it still runs.
    if (stopLate && !inverter::status().link && inverter::pending() == inverter::STOP) inverter::order(inverter::NOTHING);
    commanded = true;                    // loop() switches the relay on once the delay is over
    cmdLed(true);
    markLast();
  }
  pubRun();
}

void cmdSpeed(int pct) {
  speedCmd = constrain(pct, 0, 100);
  speedKnown = true;
  pubInt("state/speed", speedCmd);
  applySpeed(true);
  markLast();
}

void cmdPwm(int v) { if (v > 0) speedKnown = true; setPwm(v); }       // (0: may be our own, from before it was known)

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

bool changingWiring() { return changing; }
const char *changeWiring(int w, bool keepMax) {
  if (FAN_FIXED_WIRING) return "This board's relay is its own: nothing to choose.";
  if (w < 0 || w >= wiring::COUNT) return "No such inverter connection.";
  if (changing) return "Already changing: the controller is restarting.";
  if (w == S.wiring) return nullptr;
  if (settings::modbus() && inverter::pending() == inverter::STOP && inverter::status().link) return "Wait until the inverter has stopped.";
  if (commanded || relayOn) return "Stop the fan first: the inverter connection can't be changed while it runs.";
  changing = true;
  if (settings::modbus()) inverter::order(inverter::NOTHING);
  else if (settings::wired()) {            // the run output stays at "off" until the restart lets go of it
    setRelayPin(false);
    if (FAN_HAS_SPEED) analogWrite(S.pwmPin, 0);
  }
  lastDirty = false;
  rtcSave();
  settings::saveWiring(w, keepMax);
  char b[96]; snprintf(b, sizeof b, "inverter connection: %s. Restarting, stopped", wiring::LIST[w].name);
  devlog::add("fan", b);
  restarts::because("Inverter connection changed");
  ota::scheduleRestart(800);
  return nullptr;
}

void loop() {
  const uint32_t now = millis();
  noteSpeed();
  if (lockActive && now - lockStart >= lockLen) lockActive = false;
  if (settings::modbus()) loopModbus();
  // Resuming just as the broker connects: first hear the command it kept (it may be a stop).
  else if (commanded && !relayOn && !lockActive && !(resuming && mqtt::catchingUp())) {
    resuming = false;
    setRelayPin(true);
    rtcSave();
    pubRun();
  }

  if (lastDirty && now - lastDirtyAt > 5000) {   // keep flash writes few: once the commands have settled
    lastDirty = false;
    settings::saveLast(commanded ? 1 : 0, speedCmd);
  }

  if (FAN_STATUS_LED_PIN >= 0 && now - ledAt >= 2000) { ledAt = now; digitalWrite(FAN_STATUS_LED_PIN, !digitalRead(FAN_STATUS_LED_PIN)); }
}

// ---- Modbus: the inverter itself says whether it runs ----
// relayOn here = it was heard running (or, just after a restart of the board, it was before).
//  - The board restarts: nothing is sent until the inverter has said what it does, and that goes on.
//  - It stopped and hadn't answered for a while or has been off, or its fault says its power dipped or it went without
//    contact: like a power failure, so it starts again after the full start delay.
//  - It stopped otherwise (its STOP key, another fault): it stays stopped until someone says run.
static void sayFan(const char *s) { devlog::add("fan", s); }
static void lockFull() { lockActive = true; lockStart = millis(); lockLen = max(onDelayMs(), fanlogic::MIN_OFF_MS); }

static void beginModbus(bool was, const Rtc &r) {
  if (FAN_STATUS_LED_PIN >= 0) { pinMode(FAN_STATUS_LED_PIN, OUTPUT); digitalWrite(FAN_STATUS_LED_PIN, HIGH); }
  const settings::Last l = settings::loadLast();
  lockFull();
  if (was) {
    commanded = r.run; speedCmd = r.speed;
    relayOn = r.run && (r.relay & 1);
    if (relayOn) recent.start(millis());
    stopKnown = !r.run && !settings::newWiring();            // (just connected this way: it may be running by hand)
  } else if (l.run && S.resume) {
    commanded = resuming = true; speedCmd = l.speed;
  }
  if (commanded) { pwmCmd = fanlogic::speedToPwm(speedCmd, S.pwmMax); speedKnown = speedCmd > 0; writePwm(pwmCmd); }
  inverter::begin();
  rtcSave();
}

static void heardRunning(const char *why) {                   // running: what the board thinks follows
  sayFan(why);
  commanded = true; stopKnown = starting = wasStopped = false;
  resuming = lockActive = false;
  if (!relayOn) recent.start(millis());
  relayOn = true;
  markLast();
  pubRun();
  // Since start-up, what the broker kept decides. Later it is someone at the inverter, and the broker is told.
  if (judged) { settings::keepOwn(); mqtt::pub("cmd/run", "1"); }
}

static void stayStopped(const char *why) {
  sayFan(why);
  commanded = starting = false;
  stopKnown = wasStopped = true;
  inverter::order(inverter::NOTHING);
  markLast();
  pubRun();
  automode::stoppedElsewhere();
  settings::keepOwn();
  mqtt::pub("cmd/run", "0");
}

static void stoppedByItself(uint8_t fault) {                  // (relayOn or starting until now)
  char b[96];
  const bool dip = fault == 8 || fault == 9 || fault == 16;
  starting = false;
  lockFull();
  if (millis() - againAt > 3600000UL) { againAt = millis(); again = 0; }
  if (fault ? dip && again < 3 : away) {
    if (fault) again++;
    snprintf(b, sizeof b, "the inverter stopped (%s): starting again in %lu s", fault ? inverter::faultText(fault) : "it was off", (unsigned long)(lockLen / 1000));
    sayFan(b);
    rtcSave();
    pubRun();
    return;
  }
  if (fault) snprintf(b, sizeof b, "the inverter stopped: %s, Err%u. Run it again by hand", inverter::faultText(fault), fault);
  else snprintf(b, sizeof b, "stopped at the inverter");
  stayStopped(b);
}

static void loopModbus() {
  inverter::loop();
  const inverter::Status &st = inverter::status();
  static bool link = false;
  if (link != st.link) {
    link = st.link;
    if (!link) { away = true; stopSeen = false; if (inverter::pending() != inverter::STOP) { inverter::order(inverter::NOTHING); starting = false; } }
    pubRun();
  }
  if (!link || changing) return;
  const uint32_t now = millis();

  if (heard != st.heard) {                                   // a new answer to "do you run?"
    heard = st.heard;
    if (st.running) {
      stopSeen = false;
      if (commanded && inverter::pending() == inverter::STOP) {
        // told to stop and then to run again: first the stop
      } else if (commanded) {
        stopLate = false;
        if (!relayOn || !judged) {
          const bool started = starting;
          starting = false; relayOn = true; lockActive = resuming = false;
          if (started) recent.start(now); else sayFan("the inverter is running: carrying on");
          rtcSave(); pubRun();
        }
      } else if (judged ? wasStopped : !stopKnown) heardRunning(judged ? "started at the inverter" : "the inverter is running: carrying on");
      else if (inverter::pending() != inverter::STOP) { wasStopped = false; inverter::order(inverter::STOP); }
      judged = true; away = false;
    } else {
      if (commanded && (relayOn || starting)) {
        // A start takes a moment; a stop is judged with the fault that is read after it.
        if (!stopSeen && (relayOn || st.fault)) { stopSeen = true; stopFaults = st.faultHeard; stopChecks = st.checks; inverter::checkRestarted(); }
      } else {
        if (!judged || stopLate || (away && commanded)) lockFull();   // stopped no later than now
        stopLate = false;
        wasStopped = true;
      }
      if (!relayOn && !starting) away = false;
      judged = true;
    }
  }
  if (stopSeen && st.faultHeard != stopFaults && st.checks != stopChecks) {
    if (st.restarted) away = true;
    stopSeen = false;
    relayOn = false;
    wasStopped = true;
    stoppedByItself(st.fault);
    away = false;
    return;
  }
  if (!commanded || relayOn || lockActive || !judged || stopSeen || inverter::pending() == inverter::STOP || (resuming && mqtt::catchingUp())) return;
  static uint32_t resetAt = 0, resetSent = 0;
  if (!starting) {
    if (st.fault) {                                          // an old one
      if (!resetAt) resetAt = now ? now : 1;
      if (now - resetAt > 15000) { resetAt = 0; stayStopped("the inverter's fault can't be reset"); return; }
      if (now - resetSent > 2000) { resetSent = now; inverter::order(inverter::RESET); }   // (time to read the fault again)
      return;
    }
    resetAt = 0;
    resuming = false;
    writePwm(pwmCmd);
    starting = true; startAt = now;
    inverter::order(inverter::RUN);
  } else if (now - startAt > 30000) {
    startAt = now;
    sayFan("the inverter doesn't start: see its P0-02 and P0-03 on the web page");
  }
}

}  // namespace fan

// The core calls this first thing, in place of its own (which makes every pin an input).
extern "C" void resetPins() { fan::earlyPins(); }
