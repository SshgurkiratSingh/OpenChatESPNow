#include "Board.h"
#include "Bridge.h"
#include "Node.h"

#include <U8g2lib.h>
#include <Wire.h>
#include <algorithm>
#include <mbedtls/platform_util.h>

namespace {
Node node;
#ifdef OPENCHAT_SH1106
U8G2_SH1106_128X64_NONAME_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);
#else
U8G2_SSD1306_128X64_NONAME_F_HW_I2C display(U8G2_R0, U8X8_PIN_NONE);
#endif
const Mac broadcast = {255, 255, 255, 255, 255, 255};
enum class Page { Home, Chats, Contacts, Broadcast, Pair, Radios, Settings, Bridge, Thread, Compose, EnterMac, EnterName };
constexpr const char* Menu[] = {"Chats", "Contacts", "Broadcast", "Pair nearby", "Radio status", "Settings", "Phone bridge"};
constexpr Page Pages[] = {Page::Chats, Page::Contacts, Page::Broadcast, Page::Pair, Page::Radios, Page::Settings, Page::Bridge};
Page page = Page::Home;
Page parent = Page::Home;
unsigned cursor = 0;
size_t threadOffset = 0, nextThreadOffset = 0;
Mac recipient{};
String draft;
String serialLine;
bool discardSerial = false;
bool confirmSend = false;
bool comparePeer = false;
bool editingSetting = false;
int staged = 0;
String notice;
uint32_t noticeUntil = 0, awakeAt = 0, nextDraw = 0, buzzerUntil = 0, lastReceive = 0;
bool sleeping = false;
char physicalKey = 0, stableKey = 0, tapped = 0;
uint32_t changedAt = 0, pressedAt = 0, tappedAt = 0;
unsigned tapIndex = 0;
bool held = false, numeric = false;

void show(Page next) {
  page = next;
  cursor = 0;
  threadOffset = nextThreadOffset = 0;
  tapped = 0;
  comparePeer = editingSetting = confirmSend = false;
}

void flashNotice(const String& label) { notice = label; noticeUntil = millis() + 2200; }
void beep(unsigned ms) { digitalWrite(board::buzzer, HIGH); buzzerUntil = millis() + ms; }

std::vector<Mac> chatList() {
  std::vector<Mac> peers;
  for (auto it = node.messages.rbegin(); it != node.messages.rend(); ++it) {
    const Mac& peer = it->broadcast ? broadcast : it->peer;
    if (std::find(peers.begin(), peers.end(), peer) == peers.end()) peers.push_back(peer);
  }
  return peers;
}

void compose(Page returnTo, const Mac& peer) {
  parent = returnTo;
  recipient = peer;
  draft = "";
  numeric = false;
  show(Page::Compose);
}

void thread(Page returnTo, const Mac& peer) {
  parent = returnTo;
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
  if (longPress && tapped == key && draft.length()) {
    draft.setCharAt(draft.length() - 1, key);
    tapped = 0;
    return;
  }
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
    case Page::Pair: return node.nearby.size() + 1;
    case Page::Settings: return node.schema.size();
    case Page::Thread: {
      unsigned count = 0;
      for (const auto& m : node.messages) if (m.broadcast ? recipient == broadcast : m.peer == recipient) ++count;
      return count;
    }
    default: return 0;
  }
}

void input(char key, bool longPress) {
  if (sleeping) { sleeping = false; display.setPowerSave(0); awakeAt = millis(); return; }
  awakeAt = millis();
  if (node.get("keyTone") && !longPress) beep(24);
  if (longPress && key == 'L') { show(Page::Home); return; }
  if (page == Page::Compose || page == Page::EnterMac || page == Page::EnterName) {
    if (key == 'L' && !longPress) {
      if (confirmSend) confirmSend = false;
      else if (page != Page::Compose) show(Page::Contacts);
      else show(parent);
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
        if (!node.queueMessage(recipient, draft, id)) { flashNotice(node.keyReady() ? "Cannot queue message" : "Set group key via USB"); return; }
        flashNotice("Message queued");
        thread(parent == Page::Thread ? Page::Chats : parent, recipient);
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
    else show(page == Page::Thread ? parent : Page::Home);
    return;
  }
  if (page == Page::Settings && editingSetting) {
    auto option = node.schema[cursor].as<JsonObjectConst>();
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
    cursor = key == 'U' ? (cursor + size - 1) % size : (cursor + 1) % size;
    threadOffset = 0;
    return;
  }
  if (key != 'O' && key != 'R') return;
  switch (page) {
    case Page::Home: show(Pages[cursor]); break;
    case Page::Chats: if (size) thread(Page::Chats, chatList()[cursor]); break;
    case Page::Contacts:
      if (cursor < node.contacts.size()) {
        if (key == 'R') compose(Page::Contacts, node.contacts[cursor].mac);
        else thread(Page::Contacts, node.contacts[cursor].mac);
      } else if (node.get("manualMac")) { numeric = false; draft = ""; show(Page::EnterMac); }
      break;
    case Page::Broadcast:
      if (key == 'R') thread(Page::Broadcast, broadcast);
      else compose(Page::Broadcast, broadcast);
      break;
    case Page::Thread:
      if (key == 'R') threadOffset = nextThreadOffset;
      else compose(Page::Thread, recipient);
      break;
    case Page::Bridge: bridge::toggle(node); break;
    case Page::Pair:
      if (cursor == 0) {
        if (node.pairing()) node.stopPair();
        else if (!node.startPair(millis())) flashNotice("Set group key via USB");
      } else if (comparePeer && cursor <= node.nearby.size()) {
        flashNotice(node.confirmPair(recipient) ? "Awaiting other device" : "Peer unavailable");
        comparePeer = false;
      } else if (cursor <= node.nearby.size()) { recipient = node.nearby[cursor - 1].mac; comparePeer = true; }
      break;
    case Page::Settings:
      staged = node.get(node.schema[cursor]["key"]);
      editingSetting = true;
      break;
    default: break;
  }
}

char scan() {
  constexpr char keys[4][3] = {{'1','2','3'}, {'4','5','6'}, {'7','8','9'}, {'*','0','#'}};
  constexpr char nav[] = {'U','D','L','R','O'};
  char key = 0;
  unsigned count = 0;
  for (unsigned i = 0; i < 5; ++i) if (!digitalRead(board::navigation[i])) { key = nav[i]; ++count; }
  for (unsigned row = 0; row < 4; ++row) {
    digitalWrite(board::rows[row], LOW);
    delayMicroseconds(8);
    for (unsigned col = 0; col < 3; ++col) if (!digitalRead(board::columns[col])) { key = keys[row][col]; ++count; }
    digitalWrite(board::rows[row], HIGH);
  }
  return count == 1 ? key : 0;
}

void keypad(uint32_t now) {
  char key = scan();
  if (key != physicalKey) { physicalKey = key; changedAt = now; }
  if (key != stableKey && now - changedAt >= unsigned(node.get("debounce"))) {
    if (stableKey && !held) input(stableKey, false);
    stableKey = key;
    pressedAt = now;
    held = false;
  }
  if (stableKey && stableKey == physicalKey && !held && now - pressedAt >= unsigned(node.get("longPress"))) {
    bool alternate = stableKey == 'L' || ((page == Page::Compose || page == Page::EnterMac || page == Page::EnterName) &&
                     ((stableKey >= '0' && stableKey <= '9') || (stableKey == '#' && page == Page::Compose)));
    if (alternate) { held = true; input(stableKey, true); }
  }
}

void line(int y, String text, int x = 0) {
  while (text.length() && display.getUTF8Width(text.c_str()) > 128 - x) {
    size_t last = text.length() - 1;
    while (last && (uint8_t(text[last]) & 0xC0) == 0x80) --last;
    text.remove(last);
  }
  display.drawUTF8(x, y, text.c_str());
}

void heading(const String& title) {
  display.setFont(u8g2_font_6x10_tf);
  line(9, title);
  display.drawHLine(0, 12, 128);
}

size_t textBlock(String text, size_t at = 0) {
  text.replace("\n", " ");
  for (int y = 24; y <= 52 && at < text.length(); y += 10) {
    size_t end = std::min<size_t>(text.length(), at + 21);
    while (end > at && end < text.length() && (uint8_t(text[end]) & 0xC0) == 0x80) --end;
    line(y, text.substring(at, end));
    at = end;
  }
  return at < text.length() ? at : 0;
}

template<typename Row>
void list(const String& title, unsigned size, Row row, const char* empty) {
  heading(title);
  if (!size) { line(29, empty); return; }
  if (cursor >= size) cursor = 0;
  unsigned offset = (cursor / 4) * 4;
  for (unsigned i = offset; i < size && i < offset + 4; ++i)
    line(24 + (i - offset) * 10, (i == cursor ? "> " : "  ") + row(i));
}

String settingValue(JsonObjectConst setting, int v) {
  if (setting["toggle"] | false) return v ? "On" : "Off";
  if (setting["choices"].is<JsonArrayConst>()) return setting["choices"][v] | "";
  return String(v) + " " + (setting["unit"] | "");
}

void render(uint32_t now) {
  display.setContrast(node.get("contrast"));
  display.setDisplayRotation(node.get("rotation") ? U8G2_R2 : U8G2_R0);
  display.clearBuffer();
  int pin = bridge::passkey();
  if (pin >= 0) {
    heading("Bluetooth passkey");
    char code[7];
    snprintf(code, sizeof(code), "%06d", pin % 1000000);
    line(30, code);
    line(46, "Enter on your phone");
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
      heading("Broadcast");
      line(27, "OK: new broadcast");
      line(41, "Right: history");
      break;
    case Page::Radios:
      heading("Radio status");
      line(24, String("ESP-NOW  ") + (node.radio.espReady ? "ready" : "offline"));
      line(34, String("nRF24    ") + (node.radio.nrfReady ? "ready" : "offline"));
      line(44, "Mode: " + String(node.schema[0]["choices"][node.get("policy")].as<const char*>()));
      line(54, node.keyReady() ? "Group key loaded" : "USB: load group key");
      break;
    case Page::Bridge:
      heading("Phone bridge");
      line(28, bridge::connected() ? "Phone connected" : bridge::discoverable() ? "Ready to connect" : "Bluetooth hidden");
      line(44, bridge::connected() || bridge::discoverable() ? "OK: close bridge" : "OK: enable bridge");
      break;
    case Page::Pair:
      if (comparePeer) {
        heading("Compare both codes");
        auto peer = std::find_if(node.nearby.begin(), node.nearby.end(), [](const auto& item) { return item.mac == recipient; });
        if (peer == node.nearby.end()) { comparePeer = false; break; }
        line(29, node.pairCode(*peer));
        line(44, "OK only if matched");
      } else list("Pair nearby", sizeForPage(), [](unsigned i) {
        if (i) return node.nearby[i - 1].name;
        return node.pairing() ? String("Stop pairing") : String("Start pairing");
      }, "");
      break;
    case Page::Settings:
      if (editingSetting) {
        auto item = node.schema[cursor].as<JsonObjectConst>();
        heading(item["label"].as<const char*>());
        line(30, settingValue(item, staged));
        line(47, "Up/down  OK: save");
      } else list("Settings", sizeForPage(), [](unsigned i) { return String(node.schema[i]["label"].as<const char*>()); }, "");
      break;
    case Page::Thread: {
      heading(node.nameFor(recipient));
      unsigned i = 0;
      for (auto it = node.messages.rbegin(); it != node.messages.rend(); ++it) {
        if ((it->broadcast ? recipient == broadcast : it->peer == recipient) && i++ == cursor) {
          nextThreadOffset = textBlock((it->outgoing ? "Me: " : "") + it->body, threadOffset);
          line(63, nextThreadOffset ? "Right: more  OK:reply" : String(it->status) + "  OK: reply");
          break;
        }
      }
      if (!i) line(29, "OK: write message");
      if (cursor >= i) cursor = 0;
      break;
    }
    case Page::Compose:
    case Page::EnterMac:
    case Page::EnterName:
      heading(page == Page::EnterMac ? String("Enter MAC (12 hex)") : page == Page::EnterName ? String("Contact name") : node.nameFor(recipient));
      if (confirmSend) { line(28, "Send this message?"); line(44, "OK: send  Left: edit"); }
      else {
        textBlock(draft.length() > 75 ? draft.substring(draft.length() - 75) : draft);
        line(63, numeric ? "123  OK: done" : "ABC  OK: done");
      }
      break;
  }
  if (static_cast<int32_t>(noticeUntil - now) > 0 && pin < 0) {
    display.setDrawColor(0);
    display.drawBox(0, 54, 128, 10);
    display.setDrawColor(1);
    line(63, notice);
  }
  display.sendBuffer();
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
  for (auto pin : board::navigation) pinMode(pin, INPUT_PULLUP);
  pinMode(board::buzzer, OUTPUT);
  Wire.begin(board::sda, board::scl, 400000);
  display.setI2CAddress(board::oledAddress << 1);
  display.setBusClock(400000);
  display.begin();
  display.enableUTF8Print();
  node.begin();
  bridge::begin(node.name);
  show(node.get("startPanel") == 1 ? Page::Chats : node.get("startPanel") == 2 ? Page::Contacts : Page::Home);
  awakeAt = millis();
  Serial.println("OpenChat ready. Commands: STATUS, KEY <64 hex digits>");
}

void loop() {
  uint32_t now = millis();
  serialInput();
  node.tick(now);
  bridge::tick(node, now);
  keypad(now);
  if (node.lastReceive != lastReceive) {
    lastReceive = node.lastReceive;
    if (node.get("wakeOnMessage")) awakeAt = now;
    if (node.get(node.lastWasBroadcast ? "broadcastTone" : "messageTone")) beep(85);
  }
  if (buzzerUntil && static_cast<int32_t>(now - buzzerUntil) >= 0) {
    digitalWrite(board::buzzer, LOW);
    buzzerUntil = 0;
  }
  bool idle = bridge::passkey() < 0 && node.get("screenTimeout") && now - awakeAt > unsigned(node.get("screenTimeout")) * 1000;
  if (idle != sleeping) { sleeping = idle; display.setPowerSave(sleeping); }
  if (!sleeping && static_cast<int32_t>(now - nextDraw) >= 0) {
    nextDraw = now + 75;
    render(now);
  }
  delay(1);
}
