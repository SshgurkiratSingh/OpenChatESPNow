#pragma once

#include "Node.h"

namespace bridge {
void begin(const String& name);
void toggle(Node& node);
void tick(Node& node, uint32_t now);
bool connected();
bool discoverable();
int passkey();
}
