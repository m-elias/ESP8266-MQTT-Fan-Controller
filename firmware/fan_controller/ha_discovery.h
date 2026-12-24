// The message that makes this fan appear in Home Assistant by itself (MQTT device discovery).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace ha {

struct Info { const char *base, *id, *ip, *board, *version; bool hasSpeed, hasKw; };

// Writes the JSON to out (sent straight to the network, so it never sits in memory whole).
void write(Print &out, const Info &i);

// The "All fans" device: the same message from every fan. prefix: "farm/fans".
void writeAll(Print &out, const char *prefix);

}  // namespace ha
