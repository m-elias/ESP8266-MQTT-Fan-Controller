// A pretend Chinese inverter on the other end of the RS485 wires. It lives on through a restart or power cut of
// the board (its state is in a file). Commands: "inv power|cable|std <0|1>", "inv fault <n>", "inv stop|start" (its keys).
// It prints "INV RUN", "INV STOP <why>" and "INV SPEED <n>".
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
static struct Inv { int power = 1, cable = 1, std = 0, run = 0, slowing = 0, fault = 0, speed = 0, guard = 0; double heard = 0, stopAt = 0; } inv;
static std::string reply; static double replyAt = 0;
static std::string invFile() { return std::string(getenv("FLASH")) + "/inverter"; }
static double wall() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (t.tv_sec + t.tv_nsec / 1e9) * env("SPEED", 1); }
static void invSave() { FILE *f = fopen(invFile().c_str(), "wb"); fwrite(&inv, sizeof inv, 1, f); fclose(f); }
static void invLoad() { if (FILE *f = fopen(invFile().c_str(), "rb")) { if (fread(&inv, sizeof inv, 1, f) != 1) inv = Inv(); fclose(f); } }
static void say(const char *what, const char *why = "") { ::printf("INV %s%s\n", what, why); fflush(stdout); }
static void halt(const char *why, int fault = 0) { if (inv.run) say("STOP ", why); inv.run = inv.slowing = 0; if (fault) inv.fault = fault; invSave(); }
static void invTime() {
  if (inv.slowing && wall() > inv.stopAt) halt("told");
  if (inv.power && inv.run && inv.guard && wall() - inv.heard > inv.guard / 10.0) halt("no contact", 16);
  if (replyAt && wall() > replyAt) { Serial.in += reply; replyAt = 0; }
}
static uint16_t invCrc(const std::string &s) {
  uint16_t c = 0xFFFF;
  for (uint8_t b : s) { c ^= b; for (int i = 0; i < 8; i++) c = c & 1 ? c >> 1 ^ 0xA001 : c >> 1; }
  return c;
}
static std::string be(int v) { return {(char)(v >> 8), (char)v}; }
size_t Serial1Shim::write(const uint8_t *p, size_t n) {
  invTime();
  if (!inv.power || !inv.cable) return n;
  const std::string q((const char *)p, n);
  if (n != 8 || p[0] != 1 || (p[6] | p[7] << 8) != invCrc(q.substr(0, 6))) { say("bad frame"); return n; }
  inv.heard = wall();
  const int reg = p[2] << 8 | p[3], v = p[4] << 8 | p[5];
  std::string a;
  if (p[1] == 6) {
    a = q.substr(0, 6);
    if (reg == 0x1000) { inv.speed = v; say("SPEED ", std::to_string(v).c_str()); }
    else if (reg == 0x0D04) inv.guard = v;
    else if (reg == 0x2000 && v == 1) { if (!inv.fault) { if (!inv.run) say("RUN"); inv.run = 1; inv.slowing = 0; } }
    else if (reg == 0x2000 && v == 6) { if (inv.run && !inv.slowing) { inv.slowing = 1; inv.stopAt = wall() + 2; } }
    else if (reg == 0x2000 && v == 7) inv.fault = 0;
    else a = std::string("\1\x86\2", 3);
  } else {
    std::string d;
    for (int i = 0; i < v; i++) switch (reg + i) {
      case 0x3000: d += be(inv.run ? 1 : 3); break;
      case 0x8000: d += be(inv.fault); break;
      case 0x1001: d += be(inv.run ? inv.speed * 6 / 10 : 0); break;
      case 0x1004: d += be(inv.run ? 1040 : 0); break;
      case 0x1005: d += be(inv.run ? 35 : 0); break;
      case 0xF002: d += be(2); break;
      case 0xF003: d += be(9); break;
      case 0xFD04: d += be(inv.guard); break;
      default: d += be(0);
    }
    a = std::string("\1\3", 2) + (inv.std ? "" : std::string(1, 0)) + (char)d.size() + d;
  }
  const uint16_t c = invCrc(a);
  reply = (inv.std ? "" : "\x7f") + a + (char)c + (char)(c >> 8);       // (a little noise first)
  replyAt = wall() + .012;
  invSave();
  return n;
}
static void invCommand(const char *c) {
  char w[16] = ""; int v = 0;
  sscanf(c, "%15s %d", w, &v);
  invTime();
  if (!strcmp(w, "power")) { if (!v) { halt("no power"); inv.fault = inv.speed = inv.guard = 0; } inv.power = v; }
  else if (!strcmp(w, "cable")) inv.cable = v;
  else if (!strcmp(w, "std")) inv.std = v;
  else if (!strcmp(w, "fault")) halt("fault", v);
  else if (!strcmp(w, "stop")) halt("key");
  else if (!strcmp(w, "start")) { inv.run = 1; say("RUN"); }
  inv.heard = std::max(inv.heard, v && w[0] == 'p' ? wall() : 0);
  invSave();
}
