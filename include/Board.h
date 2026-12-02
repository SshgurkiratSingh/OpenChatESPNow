#pragma once

#include <Arduino.h>

namespace board {
constexpr int sda = 8;
constexpr int scl = 9;
constexpr int ce = 10;
constexpr int mosi = 11;
constexpr int sck = 12;
constexpr int miso = 13;
constexpr int csn = 14;
constexpr int rows[] = {4, 5, 6, 7};
constexpr int columns[] = {15, 16, 17};
constexpr int navigation[] = {18, 21, 42, 39, 40}; // Up, Down, Left, Right, OK. Switches to GND.
constexpr int encoderA = 18;
constexpr int encoderB = 21;
constexpr int encoderSwitch = 40;
constexpr uint8_t encoderAddress = 0x36; // Adafruit QT seesaw encoder.
constexpr uint8_t encoderSwitchOnSeesaw = 24;
constexpr int buzzer = 41; // Active buzzer or passive piezo via suitable driver.
constexpr uint8_t oledAddress = 0x3C;
#ifdef OPENCHAT_SH1107_128X128
constexpr int oledHeight = 128;
constexpr const char* oledController = "SH1107";
#else
constexpr int oledHeight = 64;
#ifdef OPENCHAT_SH1106
constexpr const char* oledController = "SH1106";
#else
constexpr const char* oledController = "SSD1306";
#endif
#endif
#ifdef OPENCHAT_ROTARY_I2C
constexpr const char* controls = "rotary-i2c";
#elif defined(OPENCHAT_ROTARY)
constexpr const char* controls = "rotary-gpio";
#else
constexpr const char* controls = "five-way";
#endif
}
