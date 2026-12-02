#include "Board.h"
#include "Bridge.h"
#include "Buzzer.h"

namespace {
uint32_t due = 0;
uint16_t duration = 0;
uint8_t remaining = 0;
Sound playing = Sound::Key;
bool sounding = false;
bool pwm = false;

bool audible(const Node& node, Sound event) {
  if (!node.get("buzzerEnabled")) return false;
  if (event == Sound::Preview) return true;
  if (event != Sound::Key && node.get("muteOnPhone") && bridge::connected()) return false;
  switch (event) {
    case Sound::Key: return node.get("keyTone");
    case Sound::Startup: return node.get("startupTone");
    case Sound::Broadcast: return node.get("broadcastTone");
    case Sound::Sent: return node.get("sendTone");
    case Sound::Paired: return node.get("pairTone");
    case Sound::Direct: return node.get("messageTone");
    case Sound::Failed: return node.get("errorTone");
    default: return false;
  }
}

void off() {
  if (pwm) ledcWrite(board::buzzer, 0);
  else digitalWrite(board::buzzer, LOW);
  sounding = false;
}

void on(const Node& node) {
  const bool passive = node.get("buzzerType");
  if (passive && !pwm) pwm = ledcAttach(board::buzzer, node.get("buzzerFreq"), 10);
  if (!passive && pwm) {
    ledcDetach(board::buzzer);
    pinMode(board::buzzer, OUTPUT);
    pwm = false;
  }
  if (passive) {
    if (pwm) ledcWriteTone(board::buzzer, node.get("buzzerFreq"));
  } else digitalWrite(board::buzzer, HIGH);
  sounding = true;
}
}

void buzzer::begin() {
  pinMode(board::buzzer, OUTPUT);
  digitalWrite(board::buzzer, LOW);
}

void buzzer::play(const Node& node, Sound event, uint32_t now) {
  if (!audible(node, event) || ((sounding || remaining) && event < playing)) return;
  playing = event;
  duration = 70;
  remaining = 0;
  switch (event) {
    case Sound::Key: duration = node.get("keyToneMs"); break;
    case Sound::Direct: duration = node.get("messageToneMs"); remaining = 1; break;
    case Sound::Broadcast: duration = node.get("broadcastToneMs"); break;
    case Sound::Failed: duration = 135; remaining = 2; break;
    case Sound::Paired: case Sound::Preview: remaining = 1; break;
    default: break;
  }
  on(node);
  due = now + duration;
}

void buzzer::tick(const Node& node, uint32_t now) {
  if (!sounding && !remaining) return;
  if (!audible(node, playing)) { off(); remaining = 0; return; }
  if (!deadlineReached(now, due)) return;
  if (sounding) { off(); due = now + 70; }
  else { --remaining; on(node); due = now + duration; }
}
