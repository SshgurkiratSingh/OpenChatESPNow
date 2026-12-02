#include "Board.h"
#include "Bridge.h"
#include "Buzzer.h"
#include "Encoder.h"
#include "Node.h"

#include <U8g2lib.h>
#include <Wire.h>
#include <algorithm>
#include <mbedtls/platform_util.h>

namespace {
Node node;
#if defined(OPENCHAT_SH1107_128X128)
U8G2_SH1107_SEEED_128X128_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);
#elif defined(OPENCHAT_SH1106)
U8G2_SH1106_128X64_NONAME_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);
#else
U8G2_SSD1306_128X64_NONAME_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);
#endif
const Mac broadcast = {255, 255, 255, 255, 255, 255};
enum class Page { Home, Chats, Contacts, Broadcast, Pair, Radios, Settings, Preferences, Bridge, Thread, Compose, EnterMac, EnterName };
constexpr const char* Menu[] = {"Chats", "Contacts", "Broadcast", "Pair nearby", "Radio status", "Settings", "Phone bridge"};
constexpr Page Pages[] = {Page::Chats, Page::Contacts, Page::Broadcast, Page::Pair, Page::Radios, Page::Settings, Page::Bridge};
Page page = Page::Home;
Page threadParent = Page::Chats;
Page composeParent = Page::Chats;
unsigned cursor = 0;
std::vector<const char*> settingGroups;
std::vector<unsigned> visibleSettings;
unsigned settingGroup = 0;
Mac recipient{};
String draft;
String serialLine;
bool discardSerial = false;
bool confirmSend = false;
bool comparePeer = false;
String displayedPairCode;
bool editingSetting = false;
int staged = 0;
String notice;
uint32_t noticeUntil = 0, awakeAt = 0, nextDraw = 0;
bool sleeping = false;
char physicalKey = 0, stableKey = 0, tapped = 0;
uint32_t changedAt = 0, pressedAt = 0, tappedAt = 0;
unsigned tapIndex = 0;
bool held = false, numeric = false;
constexpr int screenWidth = 128;
constexpr int screenHeight = board::oledHeight;
constexpr int footer = screenHeight - 2;
#ifdef OPENCHAT_ROTARY
constexpr char selectHint[] = "Turn   Click: select";
constexpr char backHint[] = "Hold: back";
#else
constexpr char selectHint[] = "Up/down   OK: select";
constexpr char backHint[] = "Left: back";
#endif

struct ThreadSlice { const Message* message; size_t offset; };
std::vector<ThreadSlice> threadSlices();
bool soundSettings() { return settingGroup < settingGroups.size() && !strcmp(settingGroups[settingGroup], "Sound"); }
unsigned preferenceIndex() { return cursor - unsigned(soundSettings()); }

void show(Page next) {
  page = next;
  cursor = 0;
  tapped = 0;
  comparePeer = editingSetting = confirmSend = false;
}

void flashNotice(const String& label) { notice = label; noticeUntil = millis() + 2200; }

std::vector<Mac> chatList() {
  std::vector<Mac> peers;
  for (auto it = node.messages.rbegin(); it != node.messages.rend(); ++it) {
    const Mac& peer = it->broadcast ? broadcast : it->peer;
    if (std::find(peers.begin(), peers.end(), peer) == peers.end()) peers.push_back(peer);
  }
  return peers;
}

void compose(Page returnTo, const Mac& peer) {
  composeParent = returnTo;
  recipient = peer;
  draft = "";
  numeric = false;
  show(Page::Compose);
}

void thread(Page returnTo, const Mac& peer) {
  threadParent = returnTo;
  recipient = peer;
  node.markRead(peer);
  show(Page::Thread);
}

String chatLabel(const Mac& peer) {
  unsigned count = 0;
  for (const auto& m : node.messages) if (m.unread && (m.broadcast ? peer == broadcast : m.peer == peer)) ++count;
  return (count ? "*" : "") + node.nameFor(peer);
}

const char* letters(char key) {
  static const char* classic[] = {" 0", ".,?!1", "abc2", "def3", "ghi4", "jkl5", "mno6", "pqrs7", "tuv8", "wxyz9"};
  static const char* first[] = {" 0", "abc1", "def2", "ghi3", "jkl4", "mno5", "pqrs6", "tuv7", "wxyz8", ".,?!9"};
  static const char* hex[] = {"0", "1", "2ABC", "3DEF", "4", "5", "6", "7", "8", "9"};
  return page == Page::EnterMac ? hex[key - '0'] : node.get("keypadLayout") ? first[key - '0'] : classic[key - '0'];
}

void typeKey(char key, bool longPress) {
  if (key == '*') {
    if (draft.length()) draft.remove(draft.length() - 1);
    tapped = 0;
    return;
  }
  if (key == '#' && !longPress) { numeric = !numeric; tapped = 0; return; }
  if (key < '0' || key > '9') return;
  unsigned limit = page == Page::EnterMac ? 12 : page == Page::EnterName ? 30 : MaxText;
  uint32_t now = millis();
  const char* options = letters(key);
  bool cycle = !numeric && !longPress && tapped == key && now - tappedAt < unsigned(node.get("multiTap")) && draft.length();
  if (cycle) tapIndex = (tapIndex + 1) % strlen(options);
  else {
    if (draft.length() >= limit) return;
    tapIndex = 0;
  }
  char value = numeric || longPress ? key : options[tapIndex];
  if (page != Page::EnterMac && node.get("autoCaps") && draft.length() == (cycle ? 1u : 0u)) value = toupper(value);
  if (cycle) draft.setCharAt(draft.length() - 1, value);
  else draft += value;
  tapped = numeric || longPress ? 0 : key;
  tappedAt = now;
}

unsigned sizeForPage() {
  switch (page) {
    case Page::Home: return sizeof(Menu) / sizeof(Menu[0]);
    case Page::Chats: return chatList().size();
    case Page::Contacts: return node.contacts.size() + (node.get("manualMac") ? 1 : 0);
    case Page::Broadcast: return 2;
    case Page::Pair: return node.nearby.size() + 1;
    case Page::Settings: return settingGroups.size();
    case Page::Preferences: return visibleSettings.size() + unsigned(soundSettings());
    case Page::Thread: return threadSlices().size();
    default: return 0;
  }
}

void openSettings(unsigned group) {
  if (group >= settingGroups.size()) return;
  settingGroup = group;
  visibleSettings.clear();
  for (unsigned i = 0; i < node.schema.size(); ++i) {
    auto item = node.schema[i];
    if (strcmp(item["group"], settingGroups[group])) continue;
    const char* applies = item["applies"] | "";
    if (!strcmp(applies, "rotary") && !strcmp(board::controls, "five-way")) continue;
    if (!strcmp(applies, "rotary-gpio") && strcmp(board::controls, "rotary-gpio")) continue;
    visibleSettings.push_back(i);
  }
  show(Page::Preferences);
}

void input(char key, bool longPress) {
  if (sleeping) { sleeping = false; display.setPowerSave(0); awakeAt = millis(); return; }
  awakeAt = millis();
  if (!longPress) buzzer::play(node, Sound::Key, awakeAt);
  if (longPress && key == 'L') { show(Page::Home); return; }
  if (page == Page::Compose || page == Page::EnterMac || page == Page::EnterName) {
    if (key == 'L' && !longPress) {
      if (confirmSend) confirmSend = false;
      else if (page != Page::Compose) show(Page::Contacts);
      else show(composeParent);
      return;
    }
    if ((key == 'O' && !longPress) || (key == '#' && longPress && page == Page::Compose)) {
      if (page == Page::EnterMac) {
        if (!parseMac(draft, recipient)) { flashNotice("Invalid MAC"); return; }
        draft = "";
        show(Page::EnterName);
      } else if (page == Page::EnterName) {
        if (!node.saveContact(recipient, draft)) { flashNotice("Cannot save contact"); return; }
        flashNotice("Contact saved");
        show(Page::Contacts);
      } else if (!draft.length()) {
        flashNotice("Enter a message");
      } else if (node.get("sendConfirm") && !confirmSend) {
        confirmSend = true;
      } else {
        String id;
        if (!node.queueMessage(recipient, draft, id)) {
          buzzer::play(node, Sound::Failed, awakeAt);
          flashNotice(node.keyReady() ? "Cannot queue message" : "Set group key via USB");
          return;
        }
        flashNotice("Message queued");
        thread(composeParent == Page::Thread ? threadParent : composeParent, recipient);
      }
      return;
    }
    if (!confirmSend) typeKey(key, longPress);
    return;
  }
  if (longPress) return;
  if (key == 'L') {
    if (editingSetting) editingSetting = false;
    else if (comparePeer) comparePeer = false;
    else if (page == Page::Preferences) { show(Page::Settings); cursor = settingGroup; }
    else show(page == Page::Thread ? threadParent : Page::Home);
    return;
  }
  if (page == Page::Preferences && editingSetting) {
    auto option = node.schema[visibleSettings[preferenceIndex()]].as<JsonObjectConst>();
    auto choices = option["choices"].as<JsonArrayConst>();
    int min = option["min"] | 0, max = option["max"] | 1;
    if (!choices.isNull()) max = choices.size() - 1;
    int step = max - min > 100 ? 10 : 1;
    if (key == 'U') staged = std::min(max, staged + step);
    if (key == 'D') staged = std::max(min, staged - step);
    if (key == 'O') {
      JsonDocument patch;
      patch[option["key"].as<const char*>()] = staged;
      flashNotice(node.change(patch.as<JsonObjectConst>()) ? "Setting saved" : "Could not apply");
      editingSetting = false;
    }
    return;
  }
  unsigned size = sizeForPage();
  if (cursor >= size) cursor = 0;
  if ((key == 'U' || key == 'D') && !comparePeer && size) {
    cursor = wrappedIndex(cursor, size, key == 'U' ? -1 : 1);
    return;
  }
  if (key != 'O' && key != 'R') return;
  switch (page) {
    case Page::Home: if (size) show(Pages[cursor]); break;
    case Page::Chats: if (size) thread(Page::Chats, chatList()[cursor]); break;
    case Page::Contacts:
      if (cursor < node.contacts.size()) {
        if (key == 'R') compose(Page::Contacts, node.contacts[cursor].mac);
        else thread(Page::Contacts, node.contacts[cursor].mac);
      } else if (node.get("manualMac")) { numeric = false; draft = ""; show(Page::EnterMac); }
      break;
    case Page::Broadcast:
      if (key == 'R' || cursor == 1) thread(Page::Broadcast, broadcast);
      else compose(Page::Broadcast, broadcast);
      break;
    case Page::Thread:
      if (key == 'R') cursor = wrappedIndex(cursor, size, 1);
      else compose(Page::Thread, recipient);
      break;
    case Page::Bridge: bridge::toggle(node); break;
    case Page::Pair:
      if (comparePeer) {
        auto peer = std::find_if(node.nearby.begin(), node.nearby.end(), [](const auto& item) { return item.mac == recipient; });
        const bool matches = peer != node.nearby.end() && displayedPairCode == node.pairCode(*peer);
        flashNotice(matches && node.confirmPair(recipient) ? "Confirmed on this unit" : "Peer changed. Try again");
        comparePeer = false;
      } else if (cursor == 0) {
        if (node.pairing()) node.stopPair();
        else if (!node.startPair(millis())) flashNotice("Set group key via USB");
      } else if (cursor <= node.nearby.size()) {
        recipient = node.nearby[cursor - 1].mac;
        displayedPairCode = "";
        comparePeer = true;
      }
      break;
    case Page::Settings: openSettings(cursor); break;
    case Page::Preferences:
      if (soundSettings() && cursor == 0) {
        buzzer::play(node, Sound::Preview, awakeAt);
        flashNotice(node.get("buzzerEnabled") ? "Playing test tone" : "Buzzer is disabled");
      } else if (size) {
        staged = node.get(node.schema[visibleSettings[preferenceIndex()]]["key"]);
        editingSetting = true;
      }
      break;
    default: break;
  }
}

char scan() {
  constexpr char keys[4][3] = {{'1','2','3'}, {'4','5','6'}, {'7','8','9'}, {'*','0','#'}};
  char key = 0;
  unsigned count = 0;
#ifdef OPENCHAT_ROTARY
  if (encoder::pressed()) { key = 'O'; ++count; }
#else
  constexpr char nav[] = {'U','D','L','R','O'};
  for (unsigned i = 0; i < 5; ++i) if (!digitalRead(board::navigation[i])) { key = nav[i]; ++count; }
#endif
  for (unsigned row = 0; row < 4; ++row) {
    digitalWrite(board::rows[row], LOW);
    delayMicroseconds(8);
    for (unsigned col = 0; col < 3; ++col) if (!digitalRead(board::columns[col])) { key = keys[row][col]; ++count; }
    digitalWrite(board::rows[row], HIGH);
  }
  return count == 1 ? key : 0;
}

void keypad(uint32_t now) {
#ifdef OPENCHAT_ROTARY
  encoder::tick(now);
  const int turns = encoder::turn(node.get("encoderDetent") ? 4 : 2, node.get("encoderReverse"));
  for (int i = 0; i < abs(turns); ++i) input(turns < 0 ? 'U' : 'D', false);
#endif
  char key = scan();
  if (key != physicalKey) { physicalKey = key; changedAt = now; }
  if (key != stableKey && now - changedAt >= unsigned(node.get("debounce"))) {
    if (stableKey && !held) input(stableKey, false);
    stableKey = key;
    pressedAt = now;
    held = false;
  }
#ifdef OPENCHAT_ROTARY
  if (stableKey == 'O' && stableKey == physicalKey && !held && now - pressedAt >= unsigned(node.get("encoderHold"))) {
    held = true;
    input('L', false);
  }
#endif
  if (stableKey && stableKey == physicalKey && !held && now - pressedAt >= unsigned(node.get("longPress"))) {
    bool alternate = stableKey == 'L' || ((page == Page::Compose || page == Page::EnterMac || page == Page::EnterName) &&
                     ((stableKey >= '0' && stableKey <= '9') || (stableKey == '#' && page == Page::Compose)));
    if (alternate) { held = true; input(stableKey, true); }
  }
}

void line(int y, String text, int x = 0, int width = screenWidth) {
  while (text.length() && display.getUTF8Width(text.c_str()) > width - x) {
    size_t last = text.length() - 1;
    while (last && (uint8_t(text[last]) & 0xC0) == 0x80) --last;
    text.remove(last);
  }
  display.drawUTF8(x, y, text.c_str());
}

void bodyFont() {
  display.setFont(node.get("largeText") ? u8g2_font_7x13_tf : u8g2_font_6x10_tf);
}

void heading(const String& title, const String& status = "") {
  display.setFont(u8g2_font_7x13B_tf);
  if (status.length()) {
    int left = screenWidth - display.getUTF8Width(status.c_str()) - 1;
    line(11, status, left);
    line(11, title, 0, left - 4);
  } else line(11, title);
  display.drawHLine(0, 14, screenWidth);
  bodyFont();
}

void hint(const String& text) {
  display.setFont(u8g2_font_6x10_tf);
  line(footer, text);
  bodyFont();
}

int rowHeight() {
  return node.get("largeText") || screenHeight == 128 ? 13 : 10;
}

size_t textBlock(const String& text, size_t at = 0, bool draw = true) {
  bodyFont();
  for (int y = 26; y <= footer - 11 && at < text.length(); y += rowHeight()) {
    size_t end = at, breakAt = at;
    while (end < text.length() && text[end] != '\n') {
      size_t next = nextUtf8Offset(text.c_str(), text.length(), end);
      if (display.getUTF8Width(text.substring(at, next).c_str()) > screenWidth - 4 && end > at) {
        if (breakAt > at) end = breakAt;
        break;
      }
      if (text[end] == ' ') breakAt = next;
      end = next;
    }
    if (draw) line(y, text.substring(at, end), 2);
    at = end;
    if (at < text.length() && text[at] == '\n') ++at;
    while (at < text.length() && text[at] == ' ') ++at;
  }
  return at;
}

String threadText(const Message& message) {
  if (message.outgoing) return "Me: " + message.body;
  if (message.broadcast && node.get("showSender")) return node.nameFor(message.peer) + ": " + message.body;
  return message.body;
}

std::vector<ThreadSlice> threadSlices() {
  std::vector<ThreadSlice> parts;
  for (auto it = node.messages.rbegin(); it != node.messages.rend(); ++it) {
    if (it->broadcast ? recipient != broadcast : it->peer != recipient) continue;
    String text = threadText(*it);
    size_t offset = 0;
    do {
      parts.push_back({&*it, offset});
      size_t next = textBlock(text, offset, false);
      if (next <= offset) break;
      offset = next;
    } while (offset < text.length());
  }
  return parts;
}

template<typename Row>
void list(const String& title, unsigned size, Row row, const char* empty, const char* footerText = selectHint) {
  if (cursor >= size) cursor = 0;
  heading(title, size ? String(cursor + 1) + "/" + String(size) : "");
  if (!size) { line(30, empty); hint(backHint); return; }
  int spacing = rowHeight();
  unsigned rows = (footer - 11 - 26) / spacing + 1;
  unsigned offset = cursor / rows * rows;
  for (unsigned i = offset; i < size && i < offset + rows; ++i) {
    int y = 26 + (i - offset) * spacing;
    if (i == cursor) {
      display.drawRBox(0, y - spacing + 2, screenWidth, spacing, 2);
      display.setDrawColor(0);
    }
    line(y, row(i), 4);
    display.setDrawColor(1);
  }
  hint(footerText);
}

String settingValue(JsonObjectConst setting, int v) {
  if (setting["toggle"] | false) return v ? "On" : "Off";
  if (setting["choices"].is<JsonArrayConst>()) return setting["choices"][v] | "";
  return String(v) + " " + (setting["unit"] | "");
}

void render(uint32_t now) {
  static int contrast = -1, rotation = -1;
  if (int value = node.get("contrast"); contrast != value) { contrast = value; display.setContrast(value); }
  int newRotation = node.get("rotation");
  const bool rotationChanged = rotation != newRotation;
  if (rotationChanged) { rotation = newRotation; display.setDisplayRotation(rotation ? U8G2_R2 : U8G2_R0); }
  display.clearBuffer();
  int pin = bridge::passkey();
  if (pin >= 0) {
    heading("Bluetooth passkey");
    char code[7];
    snprintf(code, sizeof(code), "%06d", pin % 1000000);
    display.setFont(u8g2_font_logisoso20_tn);
    display.drawStr((screenWidth - display.getStrWidth(code)) / 2, screenHeight / 2 + 10, code);
    hint("Enter on your phone");
  } else switch (page) {
    case Page::Home: list(node.name, sizeForPage(), [](unsigned i) { return String(Menu[i]); }, ""); break;
    case Page::Chats: {
      auto peers = chatList();
      list("Chats", peers.size(), [&](unsigned i) { return chatLabel(peers[i]); }, "No conversations");
      break;
    }
    case Page::Contacts:
      list("Contacts", sizeForPage(), [](unsigned i) {
        return i < node.contacts.size() ? node.contacts[i].name : String("+ Add MAC");
      }, "No contacts");
      break;
    case Page::Broadcast:
      list("Broadcast", 2, [](unsigned i) { return String(i ? "Broadcast history" : "Write broadcast"); }, "");
      break;
    case Page::Radios:
      heading("Radio status");
      line(24, String("ESP-NOW  ") + (node.radio.espReady ? "ready" : "offline"));
      line(34, String("nRF24    ") + (node.radio.nrfReady ? "ready" : "offline"));
      line(44, "Mode: " + String(node.schema[0]["choices"][node.get("policy")].as<const char*>()));
      hint(node.keyReady() ? backHint : "USB: load group key");
      break;
    case Page::Bridge:
      heading("Phone bridge");
      line(28, bridge::connected() ? "Phone connected" : bridge::discoverable() ? "Ready to connect" : "Bluetooth hidden");
      hint(bridge::connected() || bridge::discoverable() ? "Select: close bridge" : "Select: enable bridge");
      break;
    case Page::Pair:
      if (comparePeer) {
        heading("Compare both codes");
        auto peer = std::find_if(node.nearby.begin(), node.nearby.end(), [](const auto& item) { return item.mac == recipient; });
        if (peer == node.nearby.end()) { comparePeer = false; hint("Peer unavailable"); break; }
        if (!displayedPairCode.length()) displayedPairCode = node.pairCode(*peer);
        display.setFont(u8g2_font_logisoso20_tn);
        display.drawStr((screenWidth - display.getStrWidth(displayedPairCode.c_str())) / 2, screenHeight / 2 + 10, displayedPairCode.c_str());
        hint("Select if codes match");
      } else list("Pair nearby", sizeForPage(), [now](unsigned i) {
        if (i) return node.nearby[i - 1].name;
        return node.pairing() && !deadlineReached(now, node.pairUntil)
            ? String("Stop (") + String((node.pairUntil - now) / 1000 + 1) + "s)" : String("Start pairing");
      }, "");
      break;
    case Page::Settings: list("Settings", settingGroups.size(), [](unsigned i) { return String(settingGroups[i]); }, ""); break;
    case Page::Preferences:
      if (editingSetting) {
        auto item = node.schema[visibleSettings[preferenceIndex()]].as<JsonObjectConst>();
        heading("Edit setting");
        textBlock(String(item["label"].as<const char*>()) + "\n" + settingValue(item, staged));
        hint("Select: save");
      } else list(settingGroups[settingGroup], sizeForPage(), [](unsigned i) {
        if (soundSettings() && i == 0) return String("Test buzzer");
        return String(node.schema[visibleSettings[i - unsigned(soundSettings())]]["label"].as<const char*>());
      }, "");
      break;
    case Page::Thread: {
      const auto parts = threadSlices();
      if (cursor >= parts.size()) cursor = 0;
      heading(node.nameFor(recipient), parts.empty() ? "" : String(cursor + 1) + "/" + String(parts.size()));
      if (parts.empty()) line(30, "No messages yet");
      else textBlock(threadText(*parts[cursor].message), parts[cursor].offset);
      hint(parts.empty() ? "Select: write message" : String(parts[cursor].message->status) + " | Select: reply");
      break;
    }
    case Page::Compose:
    case Page::EnterMac:
    case Page::EnterName:
      heading(page == Page::EnterMac ? String("Enter MAC (12 hex)") : page == Page::EnterName ? String("Contact name") : node.nameFor(recipient));
      if (confirmSend) { line(28, "Send this message?"); hint("Select: send"); }
      else {
        size_t start = 0, end = textBlock(draft, 0, false);
        while (end < draft.length()) { start = end; end = textBlock(draft, start, false); }
        textBlock(draft, start);
        hint(String(numeric ? "123" : "ABC") + " | " + String(draft.length()) + " | Select: done");
      }
      break;
  }
  if (static_cast<int32_t>(noticeUntil - now) > 0 && pin < 0) {
    display.setDrawColor(0);
    display.drawBox(0, footer - 8, screenWidth, 10);
    display.setDrawColor(1);
    hint(notice);
  }
  constexpr size_t bufferSize = (screenWidth * screenHeight) / 8;
  static uint8_t previous[bufferSize];
  static bool first = true;
  uint8_t* buffer = display.getBufferPtr();
  if (node.get("screenInvert")) for (size_t i = 0; i < bufferSize; ++i) buffer[i] ^= 0xff;
  if (first || rotationChanged || memcmp(buffer, previous, bufferSize) != 0) {
    first = false;
    memcpy(previous, buffer, bufferSize);
    display.sendBuffer();
  }
}

void serialInput() {
  for (unsigned i = 0; i < 128 && Serial.available(); ++i) {
    char c = Serial.read();
    if (c == '\r' || c == '\n') {
      if (!discardSerial && serialLine.length()) {
        if (serialLine.startsWith("KEY ")) {
          uint8_t key[32]{};
          const bool ok = serialLine.length() == 68 && parseHex(serialLine.substring(4), key, sizeof(key)) &&
                          std::any_of(std::begin(key), std::end(key), [](uint8_t v) { return v != 0; }) && node.provision(key);
          mbedtls_platform_zeroize(key, sizeof(key));
          Serial.println(ok ? "Group key stored" : "Key rejected");
        } else if (serialLine == "STATUS") {
          Serial.printf("%s | ESP-NOW %s | nRF24 %s | Group key %s\n", macText(node.radio.address.data()).c_str(),
              node.radio.espReady ? "ready" : "offline", node.radio.nrfReady ? "ready" : "offline", node.keyReady() ? "ready" : "missing");
        } else Serial.println("Commands: STATUS, KEY <64 hex digits>");
      }
      for (unsigned n = 0; n < serialLine.length(); ++n) serialLine.setCharAt(n, '\0');
      serialLine = "";
      discardSerial = false;
    } else if (!discardSerial) {
      if (serialLine.length() >= 80) discardSerial = true;
      else serialLine += c;
    }
  }
}
}

void setup() {
  Serial.begin(115200);
  for (auto row : board::rows) { pinMode(row, OUTPUT_OPEN_DRAIN); digitalWrite(row, HIGH); }
  for (auto col : board::columns) pinMode(col, INPUT_PULLUP);
#ifndef OPENCHAT_ROTARY
  for (auto pin : board::navigation) pinMode(pin, INPUT_PULLUP);
#endif
  buzzer::begin();
  Wire.begin(board::sda, board::scl, 400000);
  display.setI2CAddress(board::oledAddress << 1);
  display.setBusClock(400000);
  display.begin();
  display.enableUTF8Print();
  display.setFontMode(1);
#ifdef OPENCHAT_ROTARY
  encoder::begin();
  if (!encoder::ready()) flashNotice("Encoder not detected");
#endif
  node.begin();
  bridge::begin(node.name);
  for (JsonObjectConst item : node.schema.as<JsonArrayConst>()) {
    const char* group = item["group"];
    if (!strcmp(group, "Rotary encoder") && !strcmp(board::controls, "five-way")) continue;
    if (settingGroups.empty() || strcmp(settingGroups.back(), group)) settingGroups.push_back(group);
  }
  show(node.get("startPanel") == 1 ? Page::Chats : node.get("startPanel") == 2 ? Page::Contacts : Page::Home);
  awakeAt = millis();
  buzzer::play(node, Sound::Startup, awakeAt);
  Serial.println("OpenChat ready. Commands: STATUS, KEY <64 hex digits>");
}

void loop() {
  uint32_t now = millis();
  serialInput();
  node.tick(now);
  bridge::tick(node, now);
  keypad(now);
  uint16_t sounds = node.takeSounds();
  if (node.get("wakeOnMessage") && (sounds & (soundBit(Sound::Direct) | soundBit(Sound::Broadcast)))) awakeAt = millis();
  for (int i = int(Sound::Preview); i >= int(Sound::Key); --i) {
    Sound event = static_cast<Sound>(i);
    if (sounds & soundBit(event)) buzzer::play(node, event, millis());
  }
  buzzer::tick(node, millis());
  now = millis();
  bool idle = bridge::passkey() < 0 && node.get("screenTimeout") && now - awakeAt > unsigned(node.get("screenTimeout")) * 1000;
  if (idle != sleeping) { sleeping = idle; display.setPowerSave(sleeping); }
  if (!sleeping && static_cast<int32_t>(now - nextDraw) >= 0) {
    nextDraw = now + node.get("oledRefresh");
    render(now);
  }
  delay(1);
}
