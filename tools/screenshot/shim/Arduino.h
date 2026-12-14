// Just enough of the Arduino core for Adafruit GFX to build on a desktop computer.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

#define PROGMEM
#define pgm_read_byte(addr) (*(const unsigned char *)(addr))
#define pgm_read_word(addr) (*(const unsigned short *)(addr))
#define pgm_read_dword(addr) (*(const unsigned long *)(addr))

typedef bool boolean;

class __FlashStringHelper;
#define F(s) (reinterpret_cast<const __FlashStringHelper *>(s))

class String : public std::string {
public:
  using std::string::string;
  String(const std::string &s) : std::string(s) {}
};

#include "Print.h"
