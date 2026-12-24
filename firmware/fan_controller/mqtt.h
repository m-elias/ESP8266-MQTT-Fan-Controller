// MQTT: the same topics as the old sketch: <prefix>/<id>/cmd/..., state/..., msg/...
// Connecting is non-blocking beyond one short socket timeout; while the broker or Wi-Fi is
// down the fan simply keeps what it was last told.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>

namespace mqtt {

void begin();
void loop();
bool connected();
bool everConnected();                        // has the broker been reached since this start?
bool catchingUp();                           // just connected: the broker is still sending what it holds
void announce();                             // tell Home Assistant (again) what this fan is
float kw();                                  // power in kW (settings::S.kwDiv > 0)
void reconnect();                            // settings changed: drop the link and connect again
// Publish <prefix>/<id>/<sub> (retained). Does nothing while not connected.
void pub(const char *sub, const char *payload);
void setPowerReading(int a0);                // last analog reading, published with the status
int  powerReading();
const char *stateText();                     // "Connected", "Waiting for Wi-Fi", ... for the web page

}  // namespace mqtt
