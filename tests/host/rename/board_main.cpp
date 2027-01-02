// One "board": the fan controller's real MQTT, settings, mode and Home Assistant code, with a pretend fan
// and a socket to a test broker. Run by rename_test.py.
//   MAC4=3b02 FLASH=<folder> PORT=<broker> SPEED=<times faster> board
// Commands on stdin: "page <name>", "run", "stop", "speed <n>"; "cut <n>": the power goes at the n-th write to the broker from now.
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

static int env(const char *k, int d) { const char *v = getenv(k); return v ? atoi(v) : d; }
static int cutIn = 0;
SerialShim Serial; EspShim ESP; WiFiShim WiFi;
uint32_t EspShim::getChipId() { return strtoul(getenv("MAC4"), nullptr, 16); }
uint32_t millis() {
  static const auto t0 = std::chrono::steady_clock::now();
  static const int speed = env("SPEED", 1);
  return 1 + std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count() * speed / 1000;
}
void delay(uint32_t ms) { usleep(ms * 1000 / env("SPEED", 1)); }

int WiFiClient::connect(const char *, uint16_t port) {
  fd = socket(AF_INET, SOCK_STREAM, 0);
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
namespace ota { void scheduleRestart(uint32_t) { printf("RESTART\n"); fflush(stdout); } }
namespace restarts { void because(const char *) {} }
namespace web { bool on() { return true; } void remote(bool) {} }

namespace fan {                                       // what it is told, and every change of it
static bool runs = false; static int spd = 0, pwmV = 0;
static void pubI(const char *s, int v) { mqtt::pub(s, String(v).c_str()); }
State state() { State s{}; s.run = runs; s.speed = spd; s.pwm = pwmV; return s; }
bool commandedOn() { return runs; }
void cmdRun(int v) {
  if (v < 2 && runs != !!v) { runs = v; printf("FAN %s\n", runs ? "ON" : "OFF"); fflush(stdout); settings::saveLast(runs, spd); }
  pubI("state/run", runs);
}
void cmdSpeed(int p) { spd = p; pwmV = fanlogic::speedToPwm(p, settings::S.pwmMax); settings::saveLast(runs, spd); pubI("state/speed", p); pubI("cmd/pwm", pwmV); }
void cmdPwm(int v) { pwmV = v; }
void cmdPwmType(int t) { settings::S.pwmType = t; settings::save(); pubI("state/pwmtype", t); }
void cmdPwmMax(int v) { settings::S.pwmMax = v; settings::save(); pubI("state/pwmmax", v); }
void cmdOnDelay(int s) { settings::S.onDelay = s; settings::save(); pubI("state/ondelay", s); }
void publishState() { pubI("state/run", runs); pubI("state/speed", spd); pubI("state/pwm", pwmV); pubI("state/ondelay", settings::S.onDelay); }
}

int main() {
  settings::begin();
  settings::S.host = "broker"; settings::S.port = env("PORT", 1883);
  const settings::Last l = settings::loadLast();
  fan::runs = l.run; fan::spd = l.speed;
  mqtt::begin();
  for (;;) {
    mqtt::loop(); automode::loop();
    pollfd p = {0, POLLIN, 0};
    if (poll(&p, 1, 0) > 0) {
      char b[80] = ""; int n = 0;
      while (n < 79 && ::read(0, b + n, 1) == 1 && b[n] != '\n') n++;
      b[n] = 0;
      if (!n) { usleep(1000); continue; }
      if (!strncmp(b, "page", 4)) { if (settings::setName(b + 5, true)) mqtt::nameChanged(); }
      else if (!strncmp(b, "cut", 3)) cutIn = atoi(b + 4);
      else if (!strncmp(b, "speed", 5)) fan::cmdSpeed(atoi(b + 6));
      else fan::cmdRun(!strcmp(b, "run"));
    }
    usleep(500);
  }
}
