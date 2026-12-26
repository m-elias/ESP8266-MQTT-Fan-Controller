// Restarting the board when it can't recover by itself: memory too low for a minute, or Wi-Fi gone
// for an hour with nobody on the setup hotspot. At most one such restart an hour, each with its
// reason in the restart record and the log. The fan carries on through it (fan.cpp, RTC memory).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace health {
void begin();
void loop();
}
