// Lists every Wi-Fi network this board hears, over and over, in each radio mode. Joins nothing,
// sends nothing over MQTT and leaves every pin alone. Serial monitor: 115200.
// To tell the fan firmware from the board and the place it's in: same board, same spot.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <ESP8266WiFi.h>

#ifndef LOOK_FOR
#define LOOK_FOR "bins"
#endif

static const char *enc(uint8_t t) {
  switch (t) {
    case ENC_TYPE_NONE: return "open";
    case ENC_TYPE_WEP:  return "WEP";
    case ENC_TYPE_TKIP: return "WPA";
    case ENC_TYPE_CCMP: return "WPA2";
    case ENC_TYPE_AUTO: return "WPA/WPA2";
  }
  return "other";
}

static void scan(const char *what, uint8_t channel, const char *only) {
  const int n = WiFi.scanNetworks(false, true, channel, (uint8 *)only);
  Serial.printf("  %s: %d heard\n", what, n);
  for (int i = 0; i < n; i++)
    Serial.printf("    ch %2d  %4d dBm  %s  %-8s  \"%s\"%s\n", WiFi.channel(i), WiFi.RSSI(i), WiFi.BSSIDstr(i).c_str(),
                  enc(WiFi.encryptionType(i)), WiFi.SSID(i).c_str(), WiFi.SSID(i).length() ? "" : " (hidden)");
  WiFi.scanDelete();
  delay(200);
}

void setup() {
  Serial.begin(115200);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoConnect(false);
  WiFi.disconnect();
  delay(300);
  Serial.printf("\n\nWi-Fi scan test, core %s, SDK %s, MAC %s\n", ESP.getCoreVersion().c_str(), ESP.getSdkVersion(), WiFi.macAddress().c_str());
  wifi_country_t c;
  if (wifi_get_country(&c)) Serial.printf("country %.2s, channels %d to %d\n", c.cc, c.schan, c.schan + c.nchan - 1);
}

void loop() {
  static const struct { WiFiPhyMode_t m; const char *name; } modes[] = {
    {WIFI_PHY_MODE_11N, "802.11n"}, {WIFI_PHY_MODE_11G, "802.11g"}, {WIFI_PHY_MODE_11B, "802.11b"}};
  for (auto &m : modes) {
    WiFi.setPhyMode(m.m);
    Serial.printf("%s\n", m.name);
    scan("all channels", 0, nullptr);
    scan("asking for \"" LOOK_FOR "\" by name", 0, LOOK_FOR);
  }
  WiFi.setPhyMode(WIFI_PHY_MODE_11N);
  Serial.println("one channel at a time");
  for (int ch = 1; ch <= 13; ch++) { char t[12]; snprintf(t, sizeof t, "ch %d", ch); scan(t, ch, nullptr); }
  Serial.println("---- again in 10 s ----");
  delay(10000);
}
