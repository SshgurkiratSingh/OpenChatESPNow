#include "ControlLogic.h"

#include <array>
#include <cassert>

int travel(const std::array<unsigned, 5>& path) {
  int count = 0;
  for (unsigned i = 1; i < path.size(); ++i) count = accumulateEncoderEdge(count, path[i - 1], path[i]);
  return count;
}

int main() {
  assert(travel({3, 2, 0, 1, 3}) == 4);
  assert(travel({3, 1, 0, 2, 3}) == -4);
  assert(travel({3, 2, 3, 2, 3}) == 0);
  assert(accumulateEncoderEdge(2, 0, 3) == 0);
  assert(accumulateEncoderEdge(128, 0, 1) == 128);
  assert(wrappedIndex(0, 6, -1) == 5);
  assert(wrappedIndex(5, 6, 1) == 0);
  assert(wrappedIndex(0, 0, 1) == 0);
  assert(!deadlineReached(0xfffffff0, 5));
  assert(deadlineReached(6, 5));
  constexpr char text[] = "A\xc3\xa9\xf0\x9f\x8c\x90";
  assert(nextUtf8Offset(text, 7, 0) == 1);
  assert(nextUtf8Offset(text, 7, 1) == 3);
  assert(nextUtf8Offset(text, 7, 3) == 7);
  assert(soundBit(Sound::Direct) != soundBit(Sound::Failed));
}
