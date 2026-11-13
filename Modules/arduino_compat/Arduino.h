#pragma once

/*
 * Minimal Arduino compatibility layer for building Arduino libraries (Adafruit GFX)
 * on STM32 HAL. Only what those libraries need; no heap usage.
 * Build with ARDUINO=100 defined so the libraries select the Arduino >= 1.0 API.
 */

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

typedef bool boolean;
typedef uint8_t byte;

// Flash and RAM share one address space on Cortex-M
#ifndef PROGMEM
#define PROGMEM
#endif

#ifndef PI
#define PI 3.1415926535897932384626433832795
#endif
#define DEG_TO_RAD    0.017453292519943295769236907684886
#define RAD_TO_DEG    57.295779513082320876798154814105
#define radians(deg)  ((deg) * DEG_TO_RAD)
#define degrees(rad)  ((rad) * RAD_TO_DEG)

class __FlashStringHelper;
#define F(string_literal) (reinterpret_cast<const __FlashStringHelper *>(string_literal))

#include "Print.h"
#include "WString.h"
