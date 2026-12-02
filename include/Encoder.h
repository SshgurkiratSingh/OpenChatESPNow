#pragma once

#include <Arduino.h>

namespace encoder {
void begin();
void tick(uint32_t now);
bool pressed();
bool ready();
int turn(unsigned transitions, bool reversed);
}
