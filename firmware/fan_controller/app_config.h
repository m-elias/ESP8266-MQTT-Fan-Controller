// MQTT fan controller: the names that make this firmware "this project" (used by src/webui too).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#define APP_NAME            "Fan Controller"
#define APP_BANNER          "MQTT Fan Controller"
#define APP_HOSTNAME        "fan-controller"       // default <name>.local
#define APP_HOTSPOT_PREFIX  "FanCtl-"              // + last 4 hex digits of the MAC
// Must be in every firmware image; one per board, so a board refuses another board's file.
#if defined(BOARD_SONOFF_POW)
#define APP_FW_MARKER       "MQTTFANCTL.POW-FW"
#elif defined(BOARD_ESP01_RELAY)
#define APP_FW_MARKER       "MQTTFANCTL.ESP01-FW"
#else
#define APP_FW_MARKER       "MQTTFANCTL-FW"
#endif
#define APP_COOKIE          "fanctl"               // sign-in cookie name

// Built-in Wi-Fi and broker: secrets.h (not committed; copy secrets.example.h), else the example.
#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

// ---- the shared core (src/webui, esp-webui-core): network, updates, sign-in, log ----
// The core's esp8266-plain version. This firmware has a page of its own (web.cpp), so it leaves
// out plain::begin(): both would use port 80.
#define WEBUI_APP_NAMESPACES "fan", "fanst"
#define WEBUI_LOG_LINES 16                         // the plain page shows them all
#define WEBUI_DEFAULT_SSID FAN_WIFI_SSID           // used until the page saves another network
#define WEBUI_DEFAULT_PASS FAN_WIFI_PASS
#define WEBUI_HOTSPOT_AFTER_MS (5UL * 60 * 1000)   // Wi-Fi lost: a router restart opens no hotspots
#define WEBUI_HOTSPOT_JOIN_MS  (60UL * 1000)       // not joined since start-up, or since "Save and join"
