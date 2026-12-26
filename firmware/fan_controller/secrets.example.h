// Built-in Wi-Fi and broker for the fan controllers. Copy this file to secrets.h (not committed)
// and fill it in; without secrets.h the build uses these placeholders.
// The plain web page can override each of them per device (kept in flash) and go back to these.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#define FAN_WIFI_SSID     ""                // "" = none built in: the setup hotspot opens instead
#define FAN_WIFI_PASS     ""
#define FAN_MQTT_HOST     "192.168.12.253"
#define FAN_MQTT_PORT     1883
#define FAN_MQTT_USER     "fans"
#define FAN_MQTT_PASS     ""
#define FAN_MQTT_PREFIX   "farm/fans"
// The setup hotspot's WPA2 password. "" = "fanctl-" and the device's 4 characters, as in its
// name: hotspot FanCtl-3B02 has the password fanctl-3b02.
#define FAN_HOTSPOT_PASS  ""
