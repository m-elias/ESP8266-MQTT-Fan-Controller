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

  if (fails) { printf("%d failed\n", fails); return 1; }
  printf("all fan rule tests passed\n");
  return 0;
}
