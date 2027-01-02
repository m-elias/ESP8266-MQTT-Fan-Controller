// MQTT fan controller for an ESP8266: a relay and a speed output for an inverter, driven over MQTT
// (farm/fans/<name>/cmd/...). Wi-Fi and the broker are built in (secrets.h); the unit's name comes
// over MQTT; one plain web page (web.cpp) for updates and overrides. The network, sign-in, updates
// and log come from the shared core (esp-webui-core, src/webui), without its pages.
//
// The rule that matters: the outputs are set safe (off) once, at power-on, and after that only a
// command changes them. Losing Wi-Fi or the broker never stops, starts or restarts the fan, and a
// firmware restart (an update, a crash, the board's own recovery restarts) doesn't either: the fan
// carries on with what it was doing (fan.cpp, RTC memory).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app_config.h"
#include "board.h"
#include "src/webui/webui.h"
#include "src/webui/net.h"
#include "settings.h"
#include "fan.h"
#include "automode.h"
#include "mqtt.h"
#include "web.h"
#include "health.h"

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

static uint32_t powerAt = 0;

void setup() {
  Serial.begin(115200);
  settings::begin();
  fan::begin();                        // outputs first: off, or carrying on after a restart
  Serial.printf("\r\n" APP_BANNER " " FW_VERSION "  |  " BOARD_NAME "  |  id %s, name %s\r\n",
                settings::deviceId(), settings::topicName());
  net::setHostname(settings::deviceId());   // fan-3b02.local, from the start
  webui::begin();                      // restart record, updates, sign-in, network (not its pages)
  web::begin();
  mqtt::begin();
  health::begin();
}

#ifdef FAN_WIFI_BENCH
#include "wifi_bench.h"
void loop() {
  using namespace bench;
  if (!(off & NO_CORE)) webui::loop();
  if (!(off & NO_APP)) { mqtt::loop(); automode::loop(); fan::loop(); web::loop(); health::loop(); }
  if (!(off & NO_ADC) && millis() - powerAt >= 2000) { powerAt = millis(); mqtt::setPowerReading(analogRead(A0)); }
  bench::loop();
  delay(off & SLOW ? 20 : 2);
}
#else
void loop() {
  webui::loop();
  mqtt::loop();
  automode::loop();
  fan::loop();
  web::loop();
  health::loop();
  if (millis() - powerAt >= 2000) { powerAt = millis(); mqtt::setPowerReading(analogRead(A0)); }
  // Not shorter: waking every 2 ms made the radio lose the access point's slow (1 Mbps) frames, so
  // networks that use them were hardly heard and the link dropped (bench: wifi_bench.h).
  delay(20);
}
#endif
