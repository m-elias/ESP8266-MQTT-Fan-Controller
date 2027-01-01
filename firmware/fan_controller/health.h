// Restarting the board when memory has been too low for a minute: at most once an hour, with its
// reason in the restart record and the log. The fan carries on through it (fan.cpp, RTC memory).
// Losing Wi-Fi or the broker never restarts it.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace health {
void begin();
void loop();
}
