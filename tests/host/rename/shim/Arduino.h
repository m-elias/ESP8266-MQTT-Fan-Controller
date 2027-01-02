// Just enough of Arduino to run the fan controller's MQTT code on a computer (rename_test.py).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
typedef uint8_t byte;
typedef bool boolean;
#define PROGMEM
#define PSTR(s) s
#define F(s) s
typedef char __FlashStringHelper;
#define pgm_read_byte_near(p) (*(const uint8_t *)(p))
#define HIGH 1
#define LOW 0
template <class T, class A, class B> T constrain(T v, A a, B b) { return v < (T)a ? (T)a : v > (T)b ? (T)b : v; }
uint32_t millis();
void delay(uint32_t ms);
inline void yield() {}
inline size_t lcpy(char *d, const char *s, size_t n) { snprintf(d, n, "%s", s); return strlen(s); }
#define strlcpy lcpy
inline char *itoa(long v, char *b, int) { sprintf(b, "%ld", v); return b; }
inline char *utoa(unsigned v, char *b, int) { sprintf(b, "%u", v); return b; }
inline char *dtostrf(double v, int w, int p, char *b) { sprintf(b, "%*.*f", w, p, v); return b; }

struct String : std::string {
  String() {}
  String(const char *s) : std::string(s ? s : "") {}
  String(const std::string &s) : std::string(s) {}
  explicit String(char c) : std::string(1, c) {}
  explicit String(int v) : std::string(std::to_string(v)) {}
  explicit String(unsigned v) : std::string(std::to_string(v)) {}
  explicit String(float v, int d) { char b[32]; snprintf(b, sizeof b, "%.*f", d, v); assign(b); }
  int indexOf(const String &s) const { return (int)find(s); }
  int indexOf(char c) const { return (int)find(c); }
  String substring(int a) const { return substring(a, (int)length()); }
  String substring(int a, int b) const {             // as on the board: limits out of range are cut, -1 = the end
    unsigned l = (unsigned)a, r = (unsigned)b, n = length();
    if (l > r) std::swap(l, r);
    if (l >= n) return String();
    return String(std::string::substr(l, std::min(r, n) - l));
  }
  void trim() {
    while (length() && isspace((unsigned char)back())) pop_back();
    while (length() && isspace((unsigned char)front())) erase(0, 1);
  }
};
inline String operator+(const String &a, const String &b) { String r = a; r.append(b); return r; }
inline String operator+(const String &a, const char *b) { String r = a; r.append(b); return r; }
inline String operator+(const char *a, const String &b) { String r = a; r.append(b); return r; }

struct Print {
  virtual ~Print() {}
  virtual size_t write(uint8_t) = 0;
  virtual size_t write(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) write(p[i]); return n; }
  virtual void flush() {}
  size_t print(const char *s) { return write((const uint8_t *)s, strlen(s)); }
  size_t print(const String &s) { return print(s.c_str()); }
  size_t print(char c) { return write((uint8_t)c); }
  size_t print(int v) { return print(std::to_string(v).c_str()); }
  size_t printf(const char *f, ...) {
    char b[2000]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
    return print(b);
  }
  template <class... A> size_t printf_P(const char *f, A... a) { return printf(f, a...); }
};
struct Stream : Print { virtual int available() = 0; virtual int read() = 0; virtual int peek() = 0; };
// The serial ports: Serial1 to the pretend inverter, Serial back from it (fake_inverter.h).
enum { SERIAL_8N1, SERIAL_8N2, SERIAL_RX_ONLY };
struct SerialShim : Print {
  std::string in;
  void begin(int, int, int = 0) {}
  void swap() {}
  int available() { return in.size(); }
  int read() { if (in.empty()) return -1; const uint8_t c = in[0]; in.erase(0, 1); return c; }
  size_t write(uint8_t) override { return 1; }
  using Print::write;
};
struct Serial1Shim : SerialShim { size_t write(const uint8_t *p, size_t n) override; };
extern SerialShim Serial;
extern Serial1Shim Serial1;
struct rst_info { uint32_t reason; };
struct EspShim {
  uint32_t getChipId();
  const rst_info *getResetInfoPtr();
  bool rtcUserMemoryRead(uint32_t word, uint32_t *p, size_t n);
  bool rtcUserMemoryWrite(uint32_t word, uint32_t *p, size_t n);
};
extern EspShim ESP;

// The pins: every change a wire would see is printed ("PIN 12 HIGH"). They and the RTC memory live in
// files, so that they outlast a restart; a "power cut" clears them (board_main.cpp).
#define INPUT 0
#define OUTPUT 1
#define A0 17
void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t v);
int digitalRead(uint8_t pin);
void analogWrite(uint8_t pin, int v);
void analogWriteFreq(uint32_t hz);
inline void analogWriteRange(int) {}
extern uint32_t GPE, GPO, GPI, pinFn[17];
#define GPF(p) pinFn[p]
#define GPFFS(x) (x)
#define GPFFS_GPIO(p) 3
template <class A, class B> typename std::common_type<A, B>::type max(A a, B b) { return a > b ? a : b; }
