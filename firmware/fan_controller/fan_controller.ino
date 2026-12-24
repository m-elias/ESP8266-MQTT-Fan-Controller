// MQTT fan controller for an ESP8266: a relay and a speed output for an inverter, driven over MQTT
// (farm/fans/<id>/cmd/...), with the shared web UI (esp-webui-core, src/webui) for set-up, Wi-Fi,
// settings and firmware updates.
//
// The rule that matters: the outputs are set safe (off) once, at power-on, and after that only a
// command changes them. Losing Wi-Fi or the broker never stops, starts or restarts the fan.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app_config.h"
#include "board.h"
#include "src/webui/webui.h"
#include "settings.h"
#include "fan.h"
#include "mqtt.h"
#include "web.h"

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

static uint32_t powerAt = 0;

void setup() {
  Serial.begin(115200);
  settings::begin();
  fan::begin();                        // outputs off, before anything else can take time
  Serial.printf("\r\n" APP_BANNER " " FW_VERSION "  |  " BOARD_NAME "  |  id %s\r\n", settings::S.id.c_str());
  web::syncHostname();                 // the network joins with the client ID's name from the start
  webui::begin();
  web::begin();
  webui::start();
  mqtt::begin();
}

void loop() {
  webui::loop();
  mqtt::loop();
  fan::loop();
  if (millis() - powerAt >= 2000) { powerAt = millis(); mqtt::setPowerReading(analogRead(A0)); }
  delay(2);
}
