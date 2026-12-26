// SPDX-License-Identifier: GPL-3.0-or-later
#include "health.h"
#include "src/webui/webui.h"      // memBlock()
#include "src/webui/devlog.h"
#include "src/webui/restarts.h"
#include <ESP8266WiFi.h>

namespace health {

static const uint32_t LOW_BLOCK      = 4096;               // biggest free block below this...
static const uint32_t LOW_FOR_MS     = 60UL * 1000;        // ...for a minute
static const uint32_t NO_WIFI_MS     = 60UL * 60 * 1000;   // Wi-Fi gone an hour, nobody on the hotspot
static const uint32_t SPACING_MS     = 60UL * 60 * 1000;   // after one of these restarts, an hour before another

// "The last restart was one of these", in the RTC memory (words 68-70, after the fan's).
struct Rtc { uint32_t magic, flag, check; };
static const uint32_t RTC_WORD = 68, MAGIC = 0x48454C31;  // "HEL1"
static bool s_spaced = false;     // the last restart was ours: wait an hour of uptime
static uint32_t s_lowSince = 0, s_wifiSince = 0, s_heldNoted = 0;

void begin() {
  Rtc r;
  if (ESP.rtcUserMemoryRead(RTC_WORD, (uint32_t *)&r, sizeof r) && r.magic == MAGIC && r.check == (r.flag ^ MAGIC))
    s_spaced = r.flag == 1;
  r = { MAGIC, 0, MAGIC };
  ESP.rtcUserMemoryWrite(RTC_WORD, (uint32_t *)&r, sizeof r);
}

static void restartFor(const char *why, const char *logText) {
  const uint32_t now = millis();
  if (s_spaced && now < SPACING_MS) {           // the last restart was for this too: not again yet
    if (!s_heldNoted || now - s_heldNoted > 600000) {
      s_heldNoted = now | 1;
      char b[96]; snprintf(b, sizeof b, "%s, but the board restarted for this under an hour ago: not again yet", logText);
      devlog::add("health", b);
    }
    return;
  }
  char b[96]; snprintf(b, sizeof b, "%s: restarting (the fan carries on)", logText);
  devlog::add("health", b);
  Rtc r = { MAGIC, 1, 1 ^ MAGIC };
  ESP.rtcUserMemoryWrite(RTC_WORD, (uint32_t *)&r, sizeof r);
  restarts::because(why);
  Serial.flush();
  delay(100);
  ESP.restart();
}

void loop() {
  static uint32_t at = 0;
  const uint32_t now = millis();
  if (now - at < 1000) return;
  at = now;

  const uint32_t block = webui::memBlock();
  if (block >= LOW_BLOCK) s_lowSince = 0;
  else if (!s_lowSince) s_lowSince = now | 1;
  else if (now - s_lowSince >= LOW_FOR_MS) {
    char t[64]; snprintf(t, sizeof t, "memory low (biggest block %u bytes) for a minute", (unsigned)block);
    restartFor("Low memory", t);
    s_lowSince = now | 1;
  }

  if (WiFi.status() == WL_CONNECTED) s_wifiSince = 0;
  else if (!s_wifiSince) s_wifiSince = now | 1;
  else if (now - s_wifiSince >= NO_WIFI_MS && WiFi.softAPgetStationNum() == 0) {
    restartFor("No Wi-Fi 1 h", "no Wi-Fi for an hour and nobody on the hotspot");
    s_wifiSince = now | 1;
  }
}

}  // namespace health
