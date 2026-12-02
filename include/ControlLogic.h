#pragma once

#include <cstddef>
#include <cstdint>

// A mechanical encoder should change one bit at a time. A reversal cancels partial motion.
constexpr int encoderTransition(unsigned before, unsigned after) {
  const unsigned changed = before ^ after;
  if (changed != 1 && changed != 2) return 0;
  return ((before >> 1) ^ (after & 1)) ? 1 : -1;
}

constexpr int accumulateEncoderEdge(int pending, unsigned before, unsigned after) {
  if ((before ^ after) == 3) return 0;
  const int movement = pending + encoderTransition(before, after);
  return movement > 128 ? 128 : movement < -128 ? -128 : movement;
}

constexpr size_t nextUtf8Offset(const char* text, size_t end, size_t at) {
  if (at >= end) return end;
  do { ++at; } while (at < end && (uint8_t(text[at]) & 0xc0) == 0x80);
  return at;
}

constexpr unsigned wrappedIndex(unsigned current, unsigned count, int direction) {
  if (!count) return 0;
  if (current >= count) current = 0;
  return direction < 0 ? (current + count - 1) % count : (current + 1) % count;
}

constexpr bool deadlineReached(uint32_t now, uint32_t due) {
  return static_cast<int32_t>(now - due) >= 0;
}

enum class Sound : uint8_t { Key, Startup, Broadcast, Sent, Paired, Direct, Failed, Preview };
constexpr uint16_t soundBit(Sound event) { return 1u << static_cast<unsigned>(event); }
