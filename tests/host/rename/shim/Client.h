#pragma once
#include "Arduino.h"
#include "IPAddress.h"
struct Client : Stream {
  virtual int connect(IPAddress ip, uint16_t port) = 0;
  virtual int connect(const char *host, uint16_t port) = 0;
  virtual int read(uint8_t *b, size_t n) = 0;
  using Stream::read;
  virtual void stop() = 0;
  virtual uint8_t connected() = 0;
  virtual operator bool() = 0;
};
