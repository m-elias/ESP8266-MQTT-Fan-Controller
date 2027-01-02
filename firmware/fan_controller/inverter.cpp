// SPDX-License-Identifier: GPL-3.0-or-later
#include "inverter.h"
#include "settings.h"
#include "src/webui/devlog.h"

namespace inverter {

static const uint8_t ADDRESS = 1, DIR_PIN = 14;
static const uint32_t ANSWER_MS = 200;
static const uint8_t LOST_AFTER = 4;                 // unanswered in a row

static const uint16_t REG_SPEED = 0x1000, REG_READINGS = 0x1001, REG_ORDER = 0x2000, REG_STATE = 0x3000, REG_FAULT = 0x8000;
static const uint16_t REG_SOURCES = 0xF002, REG_GUARD = 0xFD04, REG_GUARD_RAM = 0x0D04;   // high digit 0: not written to its flash

static Status st;
static Order want = NOTHING;
static int speedWant = -1;
static bool speedSent = false, guardSent = false;
static bool guardOk = false;                         // it has held what was sent
static int guardIs = -1;                             // s, as read back
static int16_t sourceRun = -1, sourceSpeed = -1;     // P0-02, P0-03
static uint8_t misses = 0, turn = 0;
static uint32_t lastPoll = 0, lastOrder = 0;

static uint8_t tx[8], rx[40];
static uint8_t got = 0;
static bool waiting = false;
static uint32_t askedAt = 0;

static uint16_t crc(const uint8_t *p, uint8_t n) {
  uint16_t c = 0xFFFF;
  while (n--) { c ^= *p++; for (uint8_t i = 0; i < 8; i++) c = c & 1 ? c >> 1 ^ 0xA001 : c >> 1; }
  return c;
}
static bool good(uint8_t n) { return got >= n && crc(rx, n - 2) == (uint16_t)(rx[n - 2] | rx[n - 1] << 8); }

static void ask(uint8_t fn, uint16_t reg, uint16_t v) {
  tx[0] = ADDRESS; tx[1] = fn; tx[2] = reg >> 8; tx[3] = reg; tx[4] = v >> 8; tx[5] = v;
  const uint16_t c = crc(tx, 6);
  tx[6] = c; tx[7] = c >> 8;
  while (Serial.available()) Serial.read();
  digitalWrite(DIR_PIN, HIGH);
  Serial1.write(tx, sizeof tx);
  Serial1.flush();                                   // 8 ms, until the last bit is out
  digitalWrite(DIR_PIN, LOW);
  while (Serial.available()) Serial.read();          // what the module echoed
  got = 0; waiting = true; askedAt = millis();
}

static void logLine(const char *s) { devlog::add("inverter", s); }

static uint16_t word(uint8_t at) { return rx[at] << 8 | rx[at + 1]; }

// An answer to tx: at = where a read's first value is, 0 = none (a write, or refused).
static void onAnswer(uint8_t at, bool refused) {
  const uint16_t reg = tx[2] << 8 | tx[3], v = tx[4] << 8 | tx[5];
  misses = 0;
  if (!st.link) {
    st.link = true;
    speedSent = guardSent = guardOk = false;         // it may have been off
    guardIs = sourceRun = sourceSpeed = -1;
    logLine("answers");
  }
  if (tx[1] == 6) {
    if (reg == REG_SPEED) { speedSent = refused || v == speedWant; if (refused) logLine("refused the speed"); }
    else if (reg == REG_GUARD_RAM) guardSent = true;
    else if (reg == REG_ORDER) {
      if (refused) logLine("refused a command");
      else if (v == 7 && want == RESET) want = NOTHING;
    }
    return;
  }
  if (refused) { if (reg == REG_SOURCES) sourceRun = sourceSpeed = -2; if (reg == REG_GUARD) { guardIs = -2; st.checks++; } return; }
  switch (reg) {
    case REG_STATE: {
      const uint16_t s = word(at);
      if (s < 1 || s > 3) return;
      st.running = s != 3;
      if (!++st.heard) st.heard = 1;
      if ((want == RUN && st.running) || (want == STOP && !st.running)) want = NOTHING;
      return;
    }
    case REG_FAULT: st.fault = word(at); st.faultHeard++; return;
    case REG_READINGS:
      st.hz = word(at) / 100.0f; st.volts = word(at + 4); st.amps = word(at + 6) / 100.0f; st.kw = word(at + 8) / 10.0f;
      return;
    case REG_SOURCES: {
      const int16_t r = word(at), s = word(at + 2);
      if ((r != sourceRun || s != sourceSpeed) && (r != 2 || s != 9)) {
        char b[96]; snprintf(b, sizeof b, "set P0-02 to 2 and P0-03 to 9 on it (now %d and %d), or it won't obey", r, s);
        logLine(b);
      }
      sourceRun = r; sourceSpeed = s;
      return;
    }
    case REG_GUARD:
      guardIs = word(at) / 10;
      st.checks++;
      if (guardOk && settings::S.noContact && guardIs != settings::S.noContact) { st.restarted = true; guardOk = guardSent = speedSent = false; guardIs = -1; return; }      // all again
      guardOk = guardIs == settings::S.noContact;
      if (guardIs != settings::S.noContact) {
        char b[96]; snprintf(b, sizeof b, "didn't take the no-contact stop: set PD-04 on it to %u.0", settings::S.noContact);
        logLine(b);
      }
      return;
  }
}

static void onMiss() {
  if (misses < 255) misses++;
  if (misses != LOST_AFTER || !st.link) return;
  st.link = false;
  st.hz = st.volts = st.amps = st.kw = 0;
  logLine("doesn't answer any more");
}

static void listen() {
  while (Serial.available() && got < sizeof rx) rx[got++] = Serial.read();
  // noise before the answer
  while (got && (rx[0] != ADDRESS || (got > 1 && (rx[1] & 0x7F) != tx[1]))) memmove(rx, rx + 1, --got);
  if (got > 1) {
    if (rx[1] & 0x80) { if (good(5) || good(6)) { waiting = false; onAnswer(0, true); return; } }
    else if (tx[1] == 6) { if (good(8) && !memcmp(rx, tx, 6)) { waiting = false; onAnswer(0, false); return; } }
    else {
      const uint8_t n = tx[5] * 2;                   // PD-05 = 0, the CNWeiken's factory setting: one more byte, a 0 before the count
      if (rx[2] == n && good(n + 5)) { waiting = false; onAnswer(3, false); return; }
      if (!rx[2] && rx[3] == n && good(n + 6)) { waiting = false; onAnswer(4, false); return; }
    }
  }
  if (millis() - askedAt < ANSWER_MS) return;
  waiting = false;
  onMiss();
}

void begin() {
  digitalWrite(DIR_PIN, LOW);
  pinMode(DIR_PIN, OUTPUT);
  Serial.flush();
  Serial.begin(9600, SERIAL_8N1, SERIAL_RX_ONLY);
  Serial.swap();                                     // listens on D7
  Serial1.begin(9600, SERIAL_8N2);                   // D4. Two stop bits suit an inverter set to one or two
}

void loop() {
  if (waiting) { listen(); if (waiting) return; }
  const uint32_t now = millis();
  if (!st.link) {                                    // only this, until it answers
    if (now - lastPoll >= 400) { lastPoll = now; ask(3, REG_STATE, 1); }
    return;
  }
  // (the speed before "run", so that it starts towards the right one)
  if (want == STOP && now - lastOrder >= 1000) { lastOrder = now; ask(6, REG_ORDER, 6); return; }
  if (speedWant >= 0 && !speedSent) { ask(6, REG_SPEED, speedWant); return; }
  if (want == RESET && now - lastOrder >= 1000) { lastOrder = now; ask(6, REG_ORDER, 7); return; }
  if (!guardSent) { ask(6, REG_GUARD_RAM, settings::S.noContact * 10); return; }
  if (guardIs == -1) { ask(3, REG_GUARD, 1); return; }
  if (want == RUN && now - lastOrder >= 2000) { lastOrder = now; ask(6, REG_ORDER, 1); return; }
  if (now - lastPoll < (misses ? 200 : 300)) return;
  lastPoll = now;
  turn++;                                            // the state and the fault each 0.6 s, the rest in between
  if (turn % 2) ask(3, REG_STATE, 1);
  else if (turn % 8 == 4) ask(3, REG_READINGS, 5);
  else if (turn % 64 == 8 || sourceRun == -1) ask(3, REG_SOURCES, 2);
  else ask(3, REG_FAULT, 1);
}

const Status &status() { return st; }
void order(Order o) { if (o != want) { want = o; lastOrder = millis() - 10000; } }
void checkRestarted() { st.restarted = false; guardIs = -1; }
void guardChanged() { guardOk = guardSent = false; guardIs = -1; }
Order pending() { return want; }
void speed(int v) { if (v != speedWant) { speedWant = v; speedSent = false; } }

const char *faultText(uint8_t f) {
  switch (f) {
    case 0: return "None";
    case 2: case 3: case 4: return "Overcurrent";
    case 5: case 6: case 7: return "Overvoltage";
    case 8: return "Control power";
    case 9: return "Undervoltage";
    case 10: return "Inverter overload";
    case 11: return "Motor overload";
    case 12: return "Input phase lost";
    case 13: return "Output phase lost";
    case 14: return "Overheated";
    case 15: return "External fault";
    case 16: return "No contact";
    case 23: return "Short to ground";
    default: return "Fault";
  }
}

String text() {
  if (!st.link) return st.heard ? "Doesn't answer any more" : "Doesn't answer: check A, B and its P0-02, P0-03";
  String s = st.running ? "Running, " : "Stopped, ";
  s += String(st.hz, 1) + " Hz, " + String(st.amps, 1) + " A, " + String(st.volts, 0) + " V, " + String(st.kw, 1) + " kW";
  if (st.fault) s += String("<br>") + faultText(st.fault) + " (Err" + String((int)st.fault) + ")";
  if (sourceRun >= 0 && (sourceRun != 2 || sourceSpeed != 9)) s += "<br>Set its P0-02 to 2 and P0-03 to 9, or it won't obey";
  if (guardIs != -1 && guardIs != settings::S.noContact) s += "<br>Set its PD-04 to " + String((int)settings::S.noContact) + ".0";
  return s;
}

}  // namespace inverter
