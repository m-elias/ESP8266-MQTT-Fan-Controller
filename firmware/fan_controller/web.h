// The fan controller's one plain web page: status, firmware upload, Wi-Fi, broker and name,
// the log, restart. One small script, only for the update's progress; nothing refreshes by itself.
// The server runs only when it may be needed (see web.cpp) and is removed otherwise.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace web {
void begin();
void loop();
bool on();                 // the server is running
void remote(bool on);      // MQTT <prefix>/<name>/cmd/webui: 1 on (for 30 min of no visits), 0 off
}
