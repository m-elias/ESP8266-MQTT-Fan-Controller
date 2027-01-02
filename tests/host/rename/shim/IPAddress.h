#pragma once
#include "Arduino.h"
struct IPAddress {
  uint8_t b[4] = {127, 0, 0, 1};
  IPAddress() {}
  IPAddress(uint8_t, uint8_t, uint8_t, uint8_t) {}
  uint8_t operator[](int i) const { return b[i]; }
  String toString() const { return "127.0.0.1"; }
};
