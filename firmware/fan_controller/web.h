// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace web {
void begin();          // the fan's pages and APIs on webui::server()
void syncHostname();   // the network name follows the client ID, if that's ticked (before webui::begin too)
}
