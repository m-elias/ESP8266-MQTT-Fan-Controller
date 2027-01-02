// Preferences kept in a folder, one file per key, so that they outlive a "power cut".
#pragma once
#include "Arduino.h"
#include <unistd.h>
extern int flashCutIn;                                // the power goes at this write
inline void flashWrite() { if (flashCutIn && --flashCutIn == 0) { ::printf("CUT\n"); fflush(stdout); _exit(9); } }
struct Preferences {
  std::string d;
  void begin(const char *ns, bool) { d = std::string(getenv("FLASH")) + "/" + ns + "."; }
  void end() {}
  bool get(const char *k, std::string &v) {
    FILE *f = fopen((d + k).c_str(), "rb");
    if (!f) return false;
    char b[300]; v.assign(b, fread(b, 1, sizeof b, f)); fclose(f);
    return true;
  }
  void put(const char *k, const std::string &v) {
    flashWrite();
    FILE *f = fopen((d + k).c_str(), "wb"); fwrite(v.data(), 1, v.size(), f); fclose(f);
  }
  bool isKey(const char *k) { std::string v; return get(k, v); }
  void remove(const char *k) { flashWrite(); ::remove((d + k).c_str()); }
  String getString(const char *k, const String &def) { std::string v; return get(k, v) ? String(v) : def; }
  void putString(const char *k, const String &v) { put(k, v); }
  double num(const char *k, double def) { std::string v; return get(k, v) ? atof(v.c_str()) : def; }
  uint16_t getUShort(const char *k, int def) { return num(k, def); }
  uint8_t getUChar(const char *k, int def) { return num(k, def); }
  bool getBool(const char *k, bool def) { return num(k, def); }
  float getFloat(const char *k, float def) { return num(k, def); }
  void putUShort(const char *k, uint16_t v) { put(k, std::to_string(v)); }
  void putUChar(const char *k, uint8_t v) { put(k, std::to_string(v)); }
  void putBool(const char *k, bool v) { put(k, std::to_string(v)); }
  void putFloat(const char *k, float v) { put(k, std::to_string(v)); }
};
