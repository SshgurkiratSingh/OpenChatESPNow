#include "Board.h"
#include "ControlLogic.h"
#include "Encoder.h"

#ifdef OPENCHAT_ROTARY_I2C
#include <Adafruit_seesaw.h>
#include <algorithm>
namespace {
class Dial : public Adafruit_seesaw {
 public:
  bool readWord(uint8_t group, uint8_t reg, uint32_t& word) {
    uint8_t bytes[4]{};
    if (!read(group, reg, bytes, sizeof(bytes))) return false;
    word = uint32_t(bytes[0]) << 24 | uint32_t(bytes[1]) << 16 | uint32_t(bytes[2]) << 8 | bytes[3];
    return true;
  }
};
Dial dial;
bool running = false, down = false;
bool positionKnown = false;
uint32_t lastPosition = 0;
int pending = 0;
uint32_t nextRead = 0;
}

void encoder::begin() {
  running = dial.begin(board::encoderAddress);
  if (running) dial.pinMode(board::encoderSwitchOnSeesaw, INPUT_PULLUP);
}
void encoder::tick(uint32_t now) {
  if (!running || !deadlineReached(now, nextRead)) return;
  nextRead = now + 10;
  uint32_t position, pins;
  if (!dial.readWord(SEESAW_ENCODER_BASE, SEESAW_ENCODER_POSITION, position) ||
      !dial.readWord(SEESAW_GPIO_BASE, SEESAW_GPIO_BULK, pins)) {
    positionKnown = false;
    pending = 0;
    return;
  }
  const auto delta = positionKnown ? static_cast<int32_t>(lastPosition - position) : 0;
  const int movement = static_cast<int>(std::clamp<int32_t>(delta, -32, 32));
  pending = std::clamp(pending + movement, -32, 32);
  positionKnown = true;
  lastPosition = position;
  down = !(pins & (uint32_t(1) << board::encoderSwitchOnSeesaw));
}
bool encoder::pressed() { return down; }
bool encoder::ready() { return running; }
int encoder::turn(unsigned, bool reversed) {
  const int value = pending;
  pending = 0;
  return reversed ? -value : value;
}
#elif defined(OPENCHAT_ROTARY)
namespace {
portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
volatile int edges = 0;
volatile unsigned last = 0;

unsigned ARDUINO_ISR_ATTR readPhases() {
  return (unsigned(digitalRead(board::encoderA)) << 1) | unsigned(digitalRead(board::encoderB));
}

void ARDUINO_ISR_ATTR rotate() {
  portENTER_CRITICAL_ISR(&guard);
  const unsigned state = readPhases();
  // A missed edge invalidates any unfinished detent.
  edges = accumulateEncoderEdge(edges, last, state);
  last = state;
  portEXIT_CRITICAL_ISR(&guard);
}
}
void encoder::begin() {
  pinMode(board::encoderA, INPUT_PULLUP);
  pinMode(board::encoderB, INPUT_PULLUP);
  pinMode(board::encoderSwitch, INPUT_PULLUP);
  last = readPhases();
  attachInterrupt(board::encoderA, rotate, CHANGE);
  attachInterrupt(board::encoderB, rotate, CHANGE);
}
void encoder::tick(uint32_t) {}
bool encoder::pressed() { return !digitalRead(board::encoderSwitch); }
bool encoder::ready() { return true; }
int encoder::turn(unsigned transitions, bool reversed) {
  const int divisor = transitions == 2 ? 2 : 4;
  portENTER_CRITICAL(&guard);
  const int value = edges / divisor;
  edges = edges % divisor;
  portEXIT_CRITICAL(&guard);
  return reversed ? -value : value;
}
#endif
