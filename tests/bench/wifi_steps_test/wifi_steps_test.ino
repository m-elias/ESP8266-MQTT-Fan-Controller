// Scans for Wi-Fi networks while setting the radio up like the fan firmware does, one step at a
// time, to find the step after which networks go missing. Joins nothing, no MQTT, no pins. 115200.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <ESP8266WiFi.h>

static void result(const char *what, int n) {
  Serial.printf("  %s: %d heard:", what, n);
  for (int i = 0; i < n; i++)
    Serial.printf(" %s/%d/%d", WiFi.SSID(i).length() ? WiFi.SSID(i).c_str() : "(hidden)", WiFi.channel(i), WiFi.RSSI(i));
  Serial.println();
  WiFi.scanDelete();
  delay(200);
}

static bool readA0 = false;              // step 7: the power reading, as the firmware takes it

// The fan firmware's own scan (net.cpp LongScan): 150 to 300 ms per channel.
struct LongScan : ESP8266WiFiScanClass {
  static bool start() {
    WiFi.scanDelete();
    struct scan_config c;
    memset(&c, 0, sizeof c);
    c.show_hidden = 1;
    c.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    c.scan_time.active.min = 150;
    c.scan_time.active.max = 300;
    _scanAsync = true;
    if (!wifi_station_scan(&c, reinterpret_cast<scan_done_cb_t>(&LongScan::_scanDone))) return false;
    _scanComplete = false;
    _scanStarted = true;
    return true;
  }
};

static void scans(const char *step) {
  Serial.printf("%s\n", step);
  for (int k = 0; k < 2; k++) result("normal scan", WiFi.scanNetworks(false, true));
  for (int k = 0; k < 2; k++) {
    if (!LongScan::start()) { Serial.println("  long scan refused"); continue; }
    const uint32_t t = millis();
    while (WiFi.scanComplete() == WIFI_SCAN_RUNNING && millis() - t < 15000) {
      static uint32_t at = 0;
      if (readA0 && millis() - at >= 2000) { at = millis(); analogRead(A0); }
      delay(20);
    }
    result("long scan", WiFi.scanComplete());
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.printf("\n\nWi-Fi steps test, core %s, SDK %s\n", ESP.getCoreVersion().c_str(), ESP.getSdkVersion());
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  scans("1 station only");
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  scans("2 + no Wi-Fi sleep");
  WiFi.setAutoReconnect(true);
  WiFi.setHostname("scan-test");
  scans("3 + auto reconnect, host name");
  WiFi.setPhyMode(WIFI_PHY_MODE_11G);
  scans("4 + 802.11g");
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("scan-test", nullptr, 1);
  scans("5 + open hotspot on channel 1");
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setPhyMode(WIFI_PHY_MODE_11N);
  scans("6 hotspot off, 802.11n");
  readA0 = true; analogRead(A0);
  scans("7 + analog reading every 2 s");
  Serial.println("---- done; press reset to run it again ----");
}

void loop() { delay(1000); }
