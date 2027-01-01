// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../firmware/fan_controller/fan_logic.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main() {
  using namespace fanlogic;
  // speed -> pwm
  CHECK(speedToPwm(0, 300) == 0);
  CHECK(speedToPwm(100, 300) == 300);
  CHECK(speedToPwm(50, 300) == 150);
  CHECK(speedToPwm(150, 300) == 300);     // clamped
  CHECK(speedToPwm(-5, 300) == 0);
  CHECK(speedToPwm(100, 1023) == 1023);

  // relay delay after a stop: sqrt scaling of the on-delay, never under 5 s
  CHECK(lockoutMs(300, 300, 60000) == 60000);
  CHECK(lockoutMs(75, 300, 60000) == 30000);      // sqrt(1/4) = 1/2
  CHECK(lockoutMs(0, 300, 60000) == 5000);
  CHECK(lockoutMs(3, 300, 60000) >= 5999 && lockoutMs(3, 300, 60000) <= 6000);   // sqrt(3/300) = 0.1
  CHECK(lockoutMs(1, 300, 60000) == 5000);        // 3.4 s -> raised to 5 s
  CHECK(lockoutMs(300, 300, 5000) == 5000);
  CHECK(lockoutMs(500, 300, 60000) == 60000);     // above max is max
  CHECK(lockoutMs(10, 0, 60000) == 5000);         // no divide by zero

  // slowed down just before switching off: the delay goes by the highest speed in the window
  {
    RecentMax m; uint32_t t = 0xFFFFF000u;              // across the millis() roll-over
    m.start(t);
    for (int i = 0; i < 300; i++, t += 1000) m.add(300, t, 60000);
    m.add(3, t, 60000);
    CHECK(m.get(3) == 300);
    CHECK(lockoutMs(m.get(3), 300, 60000) == 60000);
    for (int i = 0; i < 59; i++, t += 1000) m.add(3, t, 60000);
    CHECK(m.get(3) == 300);                             // still within the minute
    for (int i = 0; i < 8; i++, t += 1000) m.add(3, t, 60000);
    CHECK(m.get(3) == 3);                               // forgotten after it
    m.add(75, t, 60000);
    CHECK(m.get(3) == 75);                              // a step in between counts on its own
    m.add(3, t + 500000, 60000);
    CHECK(m.get(3) == 3);                               // a long gap
    m.add(300, t + 500000, 60000); m.start(t + 501000);
    CHECK(m.get(0) == 0);                               // a new run starts afresh
    CHECK(m.get(100) == 100);                           // never below the speed now
  }

  // run state
  CHECK(runState(false, false) == 0);
  CHECK(runState(true, true) == 1);
  CHECK(runState(false, true) == 2);

  // resume only when enabled, never after the broker has been reached, and not before the wait is over
  CHECK(!resumeDue(false, false, 999999, 120));
  CHECK(!resumeDue(true, true, 999999, 120));
  CHECK(!resumeDue(true, false, 119999, 120));
  CHECK(resumeDue(true, false, 120000, 120));

  // payload as the old sketch read it
  CHECK(payloadNumber((const unsigned char *)"75", 2) == 75);
  CHECK(payloadNumber((const unsigned char *)"75%", 3) == 75);
  CHECK(payloadNumber((const unsigned char *)"abc", 3) == 0);
  CHECK(payloadNumber((const unsigned char *)"99999999999", 11) == 100000);   // no overflow

  // warming / cooling, half a degree each way
  CHECK(!wantRun(COOLING, false, 9.6f, 10));  CHECK(wantRun(COOLING, false, 9.4f, 10));
  CHECK(wantRun(COOLING, true, 10.4f, 10));   CHECK(!wantRun(COOLING, true, 10.6f, 10));
  CHECK(!wantRun(WARMING, false, 10.4f, 10)); CHECK(wantRun(WARMING, false, 10.6f, 10));
  CHECK(wantRun(WARMING, true, 9.6f, 10));    CHECK(!wantRun(WARMING, true, 9.4f, 10));
  CHECK(wantRun(COOLING, false, -12, -5.5f)); CHECK(wantRun(MANUAL, true, 0, 0) && !wantRun(MANUAL, false, 0, 0));
  // drying
  CHECK(dryingCapacity(20, 100) == 0);
  CHECK(fabsf(dryingCapacity(20, 50) - 8.624f) < 0.01f);
  CHECK(dryingSpeed(8.624f, 8, 20, 75) == 69);
  CHECK(dryingSpeed(8.624f, 15, 20, 75) == 75);
  CHECK(dryingSpeed(0.5f, 8, 20, 75) == 20);

  if (fails) { printf("%d failed\n", fails); return 1; }
  printf("all fan rule tests passed\n");
  return 0;
}
