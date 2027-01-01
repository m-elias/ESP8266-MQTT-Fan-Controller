// MQTT: the same topics as the old sketch, under the unit's name: <prefix>/<name>/cmd/..., state/...,
// msg/...; the name comes from <prefix>/dev/<3b02>/name (retained), until then the device ID.
// Fan settings: <prefix>/<name>/config/<key> (retained); the web page on/off: <prefix>/<name>/cmd/webui.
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
uint32_t downFor();                          // ms without the broker (0 while connected)
bool catchingUp();                           // just connected: the broker is still sending what it kept
float kw();                                  // power in kW (settings::S.kwDiv > 0)
void pubWebState(bool on);                   // state/webui
void reconnect();                            // settings changed: drop the link and connect again
void nameChanged();                          // the page set the name: publish it (retained), then reconnect
// Publish <prefix>/<name>/<sub> (retained). Does nothing while not connected.
void pub(const char *sub, const char *payload);
void setPowerReading(int a0);                // last analog reading, published with the status
int  powerReading();
const char *stateText();                     // "Connected", "Waiting for Wi-Fi", ... for the web page
void pubConfig();                            // state/config: the fan settings as JSON

}  // namespace mqtt
