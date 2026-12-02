#pragma once

#include "ControlLogic.h"
#include "Node.h"

namespace buzzer {
void begin();
void play(const Node& node, Sound event, uint32_t now);
void tick(const Node& node, uint32_t now);
}
