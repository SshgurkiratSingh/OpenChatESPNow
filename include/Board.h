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
constexpr int buzzer = 41; // Optional active 3.3 V buzzer or transistor driver.
constexpr uint8_t oledAddress = 0x3C;
}
