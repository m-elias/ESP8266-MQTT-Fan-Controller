// Bench only (-DFAN_WIFI_BENCH=1, built without secrets.h): the whole firmware runs as usual, with
// its hotspot up, and scans for networks while parts of it are left out one at a time. The line
// where networks come back names the part that makes the radio miss them. Joins nothing.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ESP8266WiFi.h>
#include "board.h"
extern "C" {
#include <user_interface.h>
}

namespace bench {

enum : uint8_t { SLOW = 1, NO_ADC = 2, NO_APP = 4, NO_CORE = 8, PINS_IN = 16, NO_AP = 32, N_MODE = 64 };
struct Setup { uint8_t off; const char *name; };
static const Setup SETUPS[] = {
  {0, "firmware as it is"},
  {SLOW, "loop every 20 ms, not 2"},
  {NO_ADC, "no analog reading"},
  {NO_APP, "no fan, MQTT, page loops"},
  {NO_CORE, "no network, sign-in loops"},
  {PINS_IN, "fan and LED pins released"},
  {SLOW | NO_ADC | NO_APP | NO_CORE | PINS_IN, "all of these left out"},
  {0, "firmware as it is, again"},
  {NO_AP, "hotspot off"},
  {NO_AP | N_MODE, "hotspot off, 802.11n"},
};
static const uint8_t N_SETUPS = sizeof SETUPS / sizeof SETUPS[0], SCANS = 8;

static uint8_t at = 0, scan = 0, off = 0;
static bool scanning = false, finished = false;
static uint32_t since = 0;
static uint8_t heard[2][4];              // [without / with hidden ones][bins, guest, basement, any]

static void done(void *arg, STATUS status) {
  const uint8_t h = scan & 1;
  bool got[4] = {};
  if (status == OK)
    for (bss_info *b = (bss_info *)arg; b; b = STAILQ_NEXT(b, next)) {
      char s[33] = ""; memcpy(s, b->ssid, 32);
      got[0] |= !strcmp(s, "bins"); got[1] |= !strcmp(s, "guest"); got[2] |= !strcmp(s, "basement"); got[3] = true;
    }
  for (uint8_t i = 0; i < 4; i++) heard[h][i] += got[i];
  scan++;
  scanning = false;
  since = millis();
}

static void setUp() {
  const uint8_t was = off;
  off = SETUPS[at].off;
  const uint8_t pins[] = {FAN_DEFAULT_RELAY_PIN, FAN_DEFAULT_PWM_PIN, FAN_STATUS_LED_PIN, FAN_CMD_LED_PIN};
  if ((was ^ off) & PINS_IN) for (uint8_t p : pins) pinMode(p, off & PINS_IN ? INPUT : OUTPUT);
  if (off & NO_AP) { WiFi.softAPdisconnect(true); WiFi.mode(WIFI_STA); }
  if (off & N_MODE) WiFi.setPhyMode(WIFI_PHY_MODE_11N);
  memset(heard, 0, sizeof heard);
  scan = 0;
  since = millis();
}

static void loop() {
  if (finished || scanning) return;
  static bool started = false;
  if (!started) {
    if (millis() < 5000) return;
    started = true;
    WiFi.mode(WIFI_AP_STA);
    Serial.println("\r\nWi-Fi bench: scans out of 4 that heard each network (plain / with hidden ones)");
    setUp();
  }
  if (millis() - since < 500) return;
  if (scan < SCANS) {
    struct scan_config c;
    memset(&c, 0, sizeof c);
    c.show_hidden = scan & 1;
    scanning = wifi_station_scan(&c, done);
    if (!scanning) { Serial.println("  scan refused"); since = millis(); scan++; }
    return;
  }
  Serial.printf("  %-28s bins %u/%u  guest %u/%u  basement %u/%u  anything %u/%u\r\n", SETUPS[at].name, heard[0][0], heard[1][0],
                heard[0][1], heard[1][1], heard[0][2], heard[1][2], heard[0][3], heard[1][3]);
  if (++at >= N_SETUPS) { finished = true; Serial.println("---- bench done ----"); return; }
  setUp();
}

}  // namespace bench
