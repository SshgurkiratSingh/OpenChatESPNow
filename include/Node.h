#pragma once

#include "Radio.h"
#include "ControlLogic.h"
#include <ArduinoJson.h>
#include <Preferences.h>
#include <vector>

struct Contact {
  Mac mac;
  String name;
  bool paired;
};

struct Message {
  String id;
  Mac peer;
  String body;
  const char* status;
  bool outgoing;
  bool broadcast;
  bool unread;
};

struct Nearby {
  Mac mac;
  String name;
  uint32_t challenge;
  uint32_t seen;
  bool confirmed;
};

class Node {
 public:
  void begin();
  void tick(uint32_t now);
  void snapshot(JsonObject result, uint32_t now);
  int get(const char* key) const { return values[key].as<int>(); }
  bool change(JsonObjectConst patch);
  bool saveContact(const Mac& mac, const String& name, bool paired = false);
  bool removeContact(const Mac& mac);
  bool queueMessage(const Mac& mac, String body, String& id);
  void markRead(const Mac& peer);
  bool startPair(uint32_t now);
  void stopPair();
  bool confirmPair(const Mac& peer);
  String pairCode(const Nearby& peer) const;
  const Contact* find(const Mac& mac) const;
  String nameFor(const Mac& mac) const;
  bool provision(const uint8_t* key);
  bool keyReady() const { return haveKey; }
  bool pairing() const { return pairUntil != 0; }
  void sound(Sound event) { sounds |= soundBit(event); }
  uint16_t takeSounds() { uint16_t result = sounds; sounds = 0; return result; }
  uint32_t revision = 1;
  uint32_t pairUntil = 0;
  String name;
  Radio radio;
  JsonDocument schema;
  JsonDocument values;
  std::vector<Contact> contacts;
  std::vector<Nearby> nearby;
  std::vector<Message> messages;

 private:
  struct Pending {
    Frame frame;
    String id;
    Mac peer;
    uint32_t due;
    uint8_t round;
    uint8_t stage;
    bool broadcast;
    bool queued;
  };
  struct Seen { Nonce nonce; uint32_t at; };
  Pending outbox[4]{};
  Seen seen[64]{};
  unsigned seenHead = 0;
  Preferences flash;
  uint8_t groupKey[32]{};
  bool haveKey = false;
  uint16_t sounds = 0;
  uint32_t pairingToken = 0;
  uint32_t nextAnnounce = 0;
  Mac chosen{};
  uint32_t chosenChallenge = 0;
  bool store(const char* key, const JsonDocument& value);
  void load(const char* key, JsonDocument& value);
  bool storeContacts();
  bool storeMessages();
  bool configureRadios();
  void consume(const Frame& frame, uint32_t now);
  void transmit(Pending& job, uint32_t now);
  void control(PacketType type, const Mac& target, const uint8_t* body, size_t bytes, Link reply = Link(0));
  void announce(uint32_t now);
  void finishPair(const Nearby& peer);
  void setStatus(const String& id, const char* status);
};
