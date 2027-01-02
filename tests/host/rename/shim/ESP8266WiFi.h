#pragma once
#include "Client.h"
#define WL_CONNECTED 3
struct WiFiClient : Client {                        // a plain socket
  int fd = -1;
  int connect(IPAddress, uint16_t port) override { return connect("", port); }
  int connect(const char *, uint16_t port) override;
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t *p, size_t n) override;
  int available() override;
  int read() override { uint8_t c; return read(&c, 1) == 1 ? c : -1; }
  int read(uint8_t *b, size_t n) override;
  int peek() override { return -1; }
  void stop() override;
  uint8_t connected() override;
  operator bool() override { return fd >= 0; }
  void setTimeout(int) {}
};
struct WiFiShim {
  int status() { return WL_CONNECTED; }
  int RSSI() { return -60; }
  IPAddress localIP() { return IPAddress(); }
  String macAddress() { return "AA:BB:CC:DD:EE:FF"; }
};
extern WiFiShim WiFi;
