// One "board": the fan controller's real fan, MQTT, settings, mode and Home Assistant code, with pretend pins
// and a socket to a test broker. Run by rename_test.py.
//   MAC4=3b02 FLASH=<folder> PORT=<broker> SPEED=<times faster> board
// Commands on stdin: "page <name>", "wiring <n>" (as chosen on the page), "run", "stop", "speed <n>", "restart"; "cut <n>", "flashcut <n>": the power goes at the n-th write to the broker, or to the flash, from now.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automode.h"
#include "fan.h"
#include "fan_logic.h"
#include "mqtt.h"
#include "settings.h"
#include "web.h"
#include "src/webui/devlog.h"
#include "src/webui/ota.h"
#include "src/webui/restarts.h"
#include <ESP8266WiFi.h>
#include <chrono>
#include <csignal>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
extern "C" {
#include <user_interface.h>
}

static int env(const char *k, int d) { const char *v = getenv(k); return v ? atoi(v) : d; }
static int cutIn = 0;
int flashCutIn = 0;
SerialShim Serial; Serial1Shim Serial1; EspShim ESP; WiFiShim WiFi;
uint32_t EspShim::getChipId() { return strtoul(getenv("MAC4"), nullptr, 16); }
uint32_t millis() {
  static const auto t0 = std::chrono::steady_clock::now();
  static const int speed = env("SPEED", 1);
  return 1 + std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count() * speed / 1000;
}
void delay(uint32_t ms) { usleep(ms * 1000 / env("SPEED", 1)); }

int WiFiClient::connect(const char *, uint16_t port) {
  fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (::connect(fd, (sockaddr *)&a, sizeof a) == 0) return 1;
  stop(); return 0;
}
size_t WiFiClient::write(const uint8_t *p, size_t n) {
  if (cutIn && --cutIn == 0) { ::printf("CUT\n"); fflush(stdout); _exit(9); }
  return fd < 0 ? 0 : std::max<ssize_t>(0, send(fd, p, n, MSG_NOSIGNAL));
}
int WiFiClient::available() { int n = 0; return fd >= 0 && ioctl(fd, FIONREAD, &n) == 0 ? n : 0; }
int WiFiClient::read(uint8_t *b, size_t n) { return available() ? (int)recv(fd, b, n, 0) : -1; }
void WiFiClient::stop() { if (fd >= 0) close(fd); fd = -1; }
uint8_t WiFiClient::connected() {
  if (fd < 0) return 0;
  char c; const ssize_t r = recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);
  if (r == 0) stop();
  return fd >= 0;
}

namespace devlog { void add(const char *tag, const char *m) { printf("%s: %s\n", tag, m); fflush(stdout); } }
static uint32_t restartAt = 0;
namespace ota { void scheduleRestart(uint32_t ms) { printf("RESTART\n"); fflush(stdout); restartAt = millis() + ms; } }
namespace restarts { void because(const char *) {} }
namespace web { bool on() { return true; } void remote(bool) {} }

// ---- the chip's pins and RTC memory: what a restart leaves, in a file ----
static struct Chip { uint32_t out, in, fn[17], rtc[192], on; } chip;
uint32_t GPE, GPO, GPI, pinFn[17];
static std::string chipFile() { return std::string(getenv("FLASH")) + "/chip"; }
static void chipSave() {
  chip.out = GPO; chip.in = GPE; memcpy(chip.fn, pinFn, sizeof pinFn); chip.on = 1;
  FILE *f = fopen(chipFile().c_str(), "wb"); fwrite(&chip, sizeof chip, 1, f); fclose(f);
}
static const char *wire(uint8_t p) { return !(GPE >> p & 1) ? "open" : GPO >> p & 1 ? "HIGH" : "LOW"; }
template <class F> static void onPin(uint8_t p, F change) {
  if (p > 16) return;
  const char *was = wire(p);
  change();
  GPI = GPE & GPO;
  if (strcmp(was, wire(p)) && p != 2 && p != 16 && !(p == 14 && settings::modbus())) { ::printf("PIN %d %s\n", p, wire(p)); fflush(stdout); }   // (not the LEDs, nor the RS485 direction)
}
void pinMode(uint8_t p, uint8_t m) { onPin(p, [&] { pinFn[p] = 3; if (m == OUTPUT) GPE |= 1u << p; else { GPE &= ~(1u << p); } }); }
void digitalWrite(uint8_t p, uint8_t v) { onPin(p, [&] { if (v) GPO |= 1u << p; else GPO &= ~(1u << p); }); }
int digitalRead(uint8_t p) { return p > 16 ? 0 : GPI >> p & 1; }
static uint32_t hz = 1000;
void analogWriteFreq(uint32_t f) { hz = f; }
void analogWrite(uint8_t p, int v) {
  if (p > 16) return;
  pinMode(p, OUTPUT);
  ::printf("PWM %d %d/%u\n", p, v, v ? hz : 0); fflush(stdout);
}
const rst_info *EspShim::getResetInfoPtr() { static rst_info r; r.reason = getenv("WARM") ? REASON_SOFT_RESTART : REASON_DEFAULT_RST; return &r; }
bool EspShim::rtcUserMemoryRead(uint32_t w, uint32_t *p, size_t n) { memcpy(p, chip.rtc + w, n); return true; }
bool EspShim::rtcUserMemoryWrite(uint32_t w, uint32_t *p, size_t n) { memcpy(chip.rtc + w, p, n); return true; }
bool system_rtc_mem_read(uint8_t w, void *p, uint16_t n) { memcpy(p, chip.rtc + w - 64, n); return true; }
#include "fake_inverter.h"
extern "C" void resetPins();

int main(int, char **argv) {
  if (getenv("WARM")) if (FILE *f = fopen(chipFile().c_str(), "rb")) {
    if (fread(&chip, sizeof chip, 1, f) == 1) { GPO = chip.out; GPE = chip.in; GPI = GPE & GPO; memcpy(pinFn, chip.fn, sizeof pinFn); }
    fclose(f);
  }
  cutIn = env("CUT", 0); flashCutIn = env("FLASHCUT", 0);      // (counting on after a restart)
  resetPins();
  invLoad();
  settings::begin();
  settings::S.host = "broker"; settings::S.port = env("PORT", 1883);
  fan::begin();
  mqtt::begin();
  bool told = false;
  for (;;) {
    invTime(); mqtt::loop(); automode::loop(); fan::loop();
    if (told != fan::commandedOn()) { told = !told; printf("FAN %s\n", told ? "ON" : "OFF"); fflush(stdout); }
    if (restartAt && millis() >= restartAt) { chipSave(); setenv("WARM", "1", 1); setenv("CUT", String(cutIn).c_str(), 1); setenv("FLASHCUT", String(flashCutIn).c_str(), 1); execv(argv[0], argv); }
    pollfd p = {0, POLLIN, 0};
    if (poll(&p, 1, 0) > 0) {
      char b[80] = ""; int n = 0;
      while (n < 79 && ::read(0, b + n, 1) == 1 && b[n] != '\n') n++;
      b[n] = 0;
      if (!n) { usleep(1000); continue; }
      if (!strncmp(b, "page", 4)) { if (settings::setName(b + 5, true)) mqtt::nameChanged(); }
      else if (!strncmp(b, "wiring", 6)) { const char *e = fan::changeWiring(atoi(b + 7)); printf("WIRING %s\n", e ? e : "ok"); fflush(stdout); }
      else if (!strncmp(b, "inv ", 4)) invCommand(b + 4);
      else if (!strcmp(b, "restart")) ota::scheduleRestart(1);
      else if (!strncmp(b, "flashcut", 8)) flashCutIn = atoi(b + 9);
      else if (!strncmp(b, "cut", 3)) cutIn = atoi(b + 4);
      else if (!strncmp(b, "speed", 5)) fan::cmdSpeed(atoi(b + 6));
      else fan::cmdRun(!strcmp(b, "run"));
    }
    usleep(500);
  }
}
