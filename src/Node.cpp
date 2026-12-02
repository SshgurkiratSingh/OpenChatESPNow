#include "Node.h"
#include "Board.h"
#include "OpenChatSettings.h"

#include <algorithm>
#include <memory>
#include <esp_random.h>
#include <mbedtls/sha256.h>

namespace {
const Mac Broadcast = {255, 255, 255, 255, 255, 255};
constexpr size_t MaxContacts = 20;
bool reached(uint32_t now, uint32_t deadline) { return static_cast<int32_t>(now - deadline) >= 0; }
bool validPeer(const Mac& peer) { return !(peer[0] & 1) && peer != Mac{}; }
bool textBytes(const uint8_t* text, size_t length) {
  for (size_t i = 0; i < length; ++i) if (text[i] < 32 && text[i] != '\n' && text[i] != '\t') return false;
  return true;
}
bool allowed(JsonObjectConst item, JsonVariantConst value) {
  if (!value.is<int>()) return false;
  int number = value.as<int>();
  if (item["toggle"] | false) return number == 0 || number == 1;
  if (item["choices"].is<JsonArrayConst>()) return number >= 0 && number < int(item["choices"].size());
  return number >= item["min"].as<int>() && number <= item["max"].as<int>();
}
void jsonContact(JsonObject entry, const Contact& contact) {
  entry["mac"] = macText(contact.mac.data());
  entry["name"] = contact.name;
  entry["paired"] = contact.paired;
}
void jsonMessage(JsonObject entry, const Message& message) {
  entry["id"] = message.id;
  entry["peer"] = macText(message.peer.data());
  entry["body"] = message.body;
  entry["status"] = message.status;
  entry["outgoing"] = message.outgoing;
  entry["broadcast"] = message.broadcast;
  entry["unread"] = message.unread;
}
const char* statusText(const char* text) {
  if (!strcmp(text, "delivered")) return "delivered";
  if (!strcmp(text, "sent")) return "sent";
  if (!strcmp(text, "received")) return "received";
  return "failed"; // A reboot discards in-flight transmissions.
}
}

bool Node::store(const char* key, const JsonDocument& value) {
  String data;
  serializeJson(value, data);
  return data.length() && flash.putBytes(key, data.c_str(), data.length()) == data.length();
}

void Node::load(const char* key, JsonDocument& value) {
  value.clear();
  size_t length = flash.getBytesLength(key);
  if (!length || length > 16384) return;
  auto bytes = std::make_unique<char[]>(length);
  if (flash.getBytes(key, bytes.get(), length) == length) deserializeJson(value, bytes.get(), length);
}

void Node::begin() {
  flash.begin("openchat", false);
  haveKey = flash.getBytesLength("group-key") == sizeof(groupKey) &&
            flash.getBytes("group-key", groupKey, sizeof(groupKey)) == sizeof(groupKey);
  radio.begin();
  name = "OpenChat " + hexText(radio.address.data() + 4, 2);
  deserializeJson(schema, settingsJson);
  JsonDocument saved;
  load("settings", saved);
  for (JsonObjectConst option : schema.as<JsonArrayConst>()) {
    const char* key = option["key"];
    values[key] = allowed(option, saved[key]) ? saved[key].as<int>() : option["default"].as<int>();
  }
  configureRadios();
  load("contacts", saved);
  for (JsonObjectConst entry : saved.as<JsonArrayConst>()) {
    Mac mac;
    if (contacts.size() >= MaxContacts) break;
    if (parseMac(entry["mac"] | "", mac)) contacts.push_back({mac, entry["name"] | "", entry["paired"] | false});
  }
  load("messages", saved);
  for (JsonObjectConst entry : saved.as<JsonArrayConst>()) {
    Mac mac;
    const char* address = entry["peer"] | "";
    if (strcmp(address, "FF:FF:FF:FF:FF:FF") == 0) mac = Broadcast;
    else if (!parseMac(address, mac)) continue;
    messages.push_back({entry["id"] | "", mac, entry["body"] | "", statusText(entry["status"] | ""),
                        entry["outgoing"] | false, entry["broadcast"] | false, entry["unread"] | false});
  }
  while (messages.size() > unsigned(get("history"))) messages.erase(messages.begin());
}

bool Node::configureRadios() {
  return radio.configure(get("espChannel"), get("espPower"), get("nrfChannel"), get("nrfRate"), get("nrfPower"));
}

bool Node::change(JsonObjectConst patch) {
  if (patch.isNull() || patch.size() == 0) return false;
  JsonDocument updated = values;
  bool radioChanged = false;
  for (JsonPairConst pair : patch) {
    bool valid = false;
    for (JsonObjectConst option : schema.as<JsonArrayConst>()) {
      if (strcmp(pair.key().c_str(), option["key"]) || !allowed(option, pair.value())) continue;
      radioChanged |= strcmp(option["group"] | "", "Radio") == 0;
      updated[pair.key()] = pair.value();
      valid = true;
      break;
    }
    if (!valid) return false;
  }
  if (radioChanged) for (auto& job : outbox) if (job.queued) return false;
  JsonDocument previous = values;
  values = std::move(updated);
  if ((radioChanged && !configureRadios()) || !store("settings", values)) {
    values = std::move(previous);
    if (radioChanged) configureRadios();
    return false;
  }
  if (messages.size() > unsigned(get("history"))) {
    messages.erase(messages.begin(), messages.end() - get("history"));
    storeMessages();
  }
  ++revision;
  return true;
}

bool Node::storeContacts() {
  JsonDocument data;
  auto entries = data.to<JsonArray>();
  for (auto& contact : contacts) jsonContact(entries.add<JsonObject>(), contact);
  return store("contacts", data);
}

bool Node::storeMessages() {
  JsonDocument data;
  auto entries = data.to<JsonArray>();
  for (auto& message : messages) jsonMessage(entries.add<JsonObject>(), message);
  return store("messages", data);
}

const Contact* Node::find(const Mac& mac) const {
  for (const auto& contact : contacts) if (contact.mac == mac) return &contact;
  return nullptr;
}

String Node::nameFor(const Mac& mac) const {
  if (mac == Broadcast) return "Broadcast";
  if (const auto* entry = find(mac)) return entry->name;
  return macText(mac.data());
}

bool Node::saveContact(const Mac& mac, const String& label, bool paired) {
  String name = label;
  name.trim();
  if (!validPeer(mac) || mac == radio.address || name.length() == 0 || name.length() > 30) return false;
  auto old = contacts;
  auto entry = std::find_if(contacts.begin(), contacts.end(), [&](const auto& c) { return c.mac == mac; });
  if (entry == contacts.end()) {
    if (contacts.size() >= MaxContacts || (!paired && !get("manualMac"))) return false;
    contacts.push_back({mac, name, paired});
  } else {
    entry->name = name;
    entry->paired |= paired;
  }
  if (!storeContacts()) { contacts = std::move(old); return false; }
  ++revision;
  return true;
}

bool Node::removeContact(const Mac& mac) {
  auto old = contacts;
  auto end = std::remove_if(contacts.begin(), contacts.end(), [&](const auto& c) { return c.mac == mac; });
  if (end == contacts.end()) return false;
  contacts.erase(end, contacts.end());
  if (!storeContacts()) { contacts = std::move(old); return false; }
  ++revision;
  return true;
}

bool Node::provision(const uint8_t* key) {
  if (haveKey && memcmp(key, groupKey, sizeof(groupKey)) == 0) return true;
  for (auto& job : outbox) if (job.queued) return false;
  if (flash.putBytes("group-key", key, sizeof(groupKey)) != sizeof(groupKey)) return false;
  memcpy(groupKey, key, sizeof(groupKey));
  haveKey = true;
  stopPair();
  ++revision;
  return true;
}

bool Node::queueMessage(const Mac& mac, String body, String& id) {
  body.trim();
  if (!haveKey || !body.length() || body.length() > MaxText || mac == radio.address ||
      (mac != Broadcast && !validPeer(mac)) || !textBytes(reinterpret_cast<const uint8_t*>(body.c_str()), body.length())) return false;
  int mode = get("policy");
  if ((mode == 0 && !radio.espReady) || (mode == 1 && !radio.nrfReady) ||
      (!radio.espReady && !radio.nrfReady)) return false;
  auto* job = std::find_if(std::begin(outbox), std::end(outbox), [](const auto& j) { return !j.queued; });
  if (job == std::end(outbox)) return false;
  if (!seal(job->frame, PacketType::Message, radio.address.data(), mac.data(),
            reinterpret_cast<const uint8_t*>(body.c_str()), body.length(), groupKey)) return false;
  id = hexText(job->frame.bytes + 14, 12);
  auto old = messages;
  if (messages.size() >= unsigned(get("history"))) messages.erase(messages.begin());
  messages.push_back({id, mac, body, "queued", true, mac == Broadcast, false});
  if (!storeMessages()) { messages = std::move(old); return false; }
  job->id = id;
  job->peer = mac;
  job->due = millis();
  job->round = job->stage = 0;
  job->broadcast = mac == Broadcast;
  job->queued = true;
  ++revision;
  return true;
}

void Node::setStatus(const String& id, const char* status) {
  sound(!strcmp(status, "failed") ? Sound::Failed : Sound::Sent);
  for (auto& message : messages) if (message.id == id && message.outgoing) {
    message.status = status;
    storeMessages();
    ++revision;
    return;
  }
}

void Node::markRead(const Mac& peer) {
  bool dirty = false;
  for (auto& message : messages) if (message.unread && (message.broadcast ? peer == Broadcast : message.peer == peer)) {
    message.unread = false;
    dirty = true;
  }
  if (dirty) { storeMessages(); ++revision; }
}

void Node::transmit(Pending& job, uint32_t now) {
  int mode = get("policy");
  Link primary = (mode == 1 || (mode >= 2 && get("primary") == 1)) ? Nrf : Esp;
  if (mode >= 2 && (primary == Esp ? !radio.espReady : !radio.nrfReady)) primary = primary == Esp ? Nrf : Esp;
  Link secondary = primary == Esp ? Nrf : Esp;
  bool both = mode >= 2 && radio.espReady && radio.nrfReady;
  int rounds = job.broadcast ? get("broadcastRepeats") : 1 + get("retries");
  if (job.round >= rounds && job.stage == 0) {
    job.queued = false;
    if (!job.broadcast) setStatus(job.id, "failed");
    for (const auto& message : messages) if (message.id == job.id && !strcmp(message.status, "queued")) {
      setStatus(job.id, "failed");
      break;
    }
    return;
  }
  Link link = job.stage || (job.broadcast && both && mode == 2 && (job.round & 1)) ? secondary : primary;
  bool accepted = radio.send(job.frame, link);
  if (job.broadcast && accepted) {
    for (const auto& message : messages) if (message.id == job.id && !strcmp(message.status, "queued")) {
      setStatus(job.id, "sent");
      break;
    }
  }
  if (!job.stage && both && (mode == 3 || !job.broadcast || rounds == 1)) {
    job.stage = 1;
    job.due = now + (mode == 2 && !job.broadcast ? get("failover") : get("stagger"));
  } else {
    job.stage = 0;
    ++job.round;
    job.due = now + (job.broadcast ? get("broadcastGap") : get("ackTimeout") + (esp_random() % 150));
  }
}

void Node::control(PacketType type, const Mac& target, const uint8_t* body, size_t size, Link reply) {
  Frame frame{};
  if (!haveKey || !seal(frame, type, radio.address.data(), target.data(), body, size, groupKey)) return;
  if (reply == Esp || reply == Nrf) radio.send(frame, reply);
  else {
    if (get("policy") != 1) radio.send(frame, Esp);
    if (get("policy") != 0) radio.send(frame, Nrf);
  }
}

bool Node::startPair(uint32_t now) {
  if (!haveKey) return false;
  if (pairing()) return true;
  nearby.clear();
  chosen = {};
  pairingToken = esp_random();
  pairUntil = now + get("pairWindow") * 1000;
  nextAnnounce = now;
  ++revision;
  return true;
}

void Node::stopPair() {
  if (!pairing()) return;
  pairUntil = 0;
  nearby.clear();
  chosen = {};
  ++revision;
}

String Node::pairCode(const Nearby& peer) const {
  uint8_t digest[32], transcript[20];
  bool first = radio.address < peer.mac;
  size_t own = first ? 0 : 10, other = first ? 10 : 0;
  memcpy(transcript + own, radio.address.data(), 6);
  memcpy(transcript + own + 6, &pairingToken, 4);
  memcpy(transcript + other, peer.mac.data(), 6);
  memcpy(transcript + other + 6, &peer.challenge, 4);
  mbedtls_sha256(transcript, sizeof(transcript), digest, 0);
  unsigned number = (uint32_t(digest[0]) << 16 | uint32_t(digest[1]) << 8 | digest[2]) % 1000000;
  char code[7];
  snprintf(code, sizeof(code), "%06u", number);
  return code;
}

bool Node::confirmPair(const Mac& mac) {
  if (!pairing()) return false;
  for (const auto& peer : nearby) if (peer.mac == mac) {
    chosen = mac;
    chosenChallenge = peer.challenge;
    nextAnnounce = millis();
    if (peer.confirmed) finishPair(peer);
    ++revision;
    return true;
  }
  return false;
}

void Node::finishPair(const Nearby& peer) {
  if (peer.mac != chosen || peer.challenge != chosenChallenge) return;
  const Contact* current = find(peer.mac);
  if ((!current || !current->paired) && saveContact(peer.mac, peer.name, true)) sound(Sound::Paired);
}

void Node::announce(uint32_t now) {
  uint8_t buffer[36];
  memcpy(buffer, &pairingToken, 4);
  memcpy(buffer + 4, name.c_str(), name.length());
  control(PacketType::Discovery, Broadcast, buffer, 4 + name.length());
  if (chosen != Mac{}) {
    memcpy(buffer + 4, &chosenChallenge, 4);
    control(PacketType::PairAccept, chosen, buffer, 8);
  }
  nextAnnounce = now + get("announceGap") + esp_random() % 450;
}

void Node::consume(const Frame& frame, uint32_t now) {
  if (!haveKey) return;
  if ((get("policy") == 0 && frame.link != Esp) || (get("policy") == 1 && frame.link != Nrf)) return;
  Mac from, to;
  memcpy(from.data(), frame.bytes + 2, 6);
  memcpy(to.data(), frame.bytes + 8, 6);
  if (!validPeer(from) || from == radio.address || (to != Broadcast && to != radio.address)) return;
  uint8_t body[MaxText + 1];
  size_t length;
  if (!openFrame(frame, body, length, groupKey)) return;
  body[length] = 0;
  PacketType type = static_cast<PacketType>(frame.bytes[1]);
  if (type == PacketType::Ack && length == 12 && to == radio.address) {
    String id = hexText(body, length);
    for (auto& job : outbox) if (job.queued && !job.broadcast && job.peer == from && job.id == id) {
      job.queued = false;
      setStatus(id, "delivered");
      return;
    }
  } else if (type == PacketType::Message && length && textBytes(body, length)) {
    bool broadcast = to == Broadcast;
    if (broadcast && !get("unknownBroadcast") && !find(from)) return;
    Nonce nonce;
    memcpy(nonce.data(), frame.bytes + 14, nonce.size());
    String id = hexText(nonce.data(), nonce.size());
    bool duplicate = false;
    for (const auto& message : messages) if (message.id == id) { duplicate = true; break; }
    if (!duplicate) for (const auto& entry : seen) if (entry.nonce == nonce &&
        now - entry.at <= unsigned(get("repeatWindow") * 1000)) { duplicate = true; break; }
    if (!duplicate) {
      auto old = messages;
      if (messages.size() >= unsigned(get("history"))) messages.erase(messages.begin());
      messages.push_back({id, from, reinterpret_cast<char*>(body), "received", false, broadcast, true});
      if (!storeMessages()) { messages = std::move(old); return; }
      seen[seenHead++ % (sizeof(seen) / sizeof(seen[0]))] = {nonce, now};
      sound(broadcast ? Sound::Broadcast : Sound::Direct);
      ++revision;
    }
    if (!broadcast) control(PacketType::Ack, from, nonce.data(), nonce.size(), frame.link);
  } else if (pairing() && type == PacketType::Discovery && to == Broadcast && length > 4 && length <= 34 &&
             !memchr(body + 4, 0, length - 4)) {
    uint32_t token;
    memcpy(&token, body, 4);
    for (auto& peer : nearby) if (peer.mac == from) {
      peer.seen = now;
      if (peer.challenge != token) {
        peer.challenge = token;
        peer.confirmed = false;
        ++revision;
      }
      return;
    }
    if (nearby.size() >= 10) return;
    nearby.push_back({from, reinterpret_cast<char*>(body + 4), token, now, false});
    ++revision;
  } else if (pairing() && type == PacketType::PairAccept && to == radio.address && length == 8) {
    uint32_t remoteToken, localToken;
    memcpy(&remoteToken, body, 4);
    memcpy(&localToken, body + 4, 4);
    if (localToken != pairingToken) return;
    for (auto& peer : nearby) if (peer.mac == from && peer.challenge == remoteToken) {
      if (!peer.confirmed) { peer.confirmed = true; ++revision; }
      finishPair(peer);
    }
  }
}

void Node::tick(uint32_t now) {
  radio.tick(now, get("fragmentGap"), get("assemblyTimeout"));
  if (pairing() && reached(now, pairUntil)) stopPair();
  Frame frame;
  for (unsigned i = 0; i < 4 && radio.receive(frame); ++i) consume(frame, now);
  if (pairing()) {
    auto expired = std::remove_if(nearby.begin(), nearby.end(), [&](const auto& peer) { return now - peer.seen > 12000; });
    if (expired != nearby.end()) { nearby.erase(expired, nearby.end()); ++revision; }
    if (reached(now, nextAnnounce)) announce(now);
  }
  for (auto& job : outbox) if (job.queued && reached(now, job.due)) transmit(job, now);
}

void Node::snapshot(JsonObject result, uint32_t now) {
  result["version"] = 1;
  result["revision"] = revision;
  result["name"] = name;
  result["mac"] = macText(radio.address.data());
  result["keyReady"] = keyReady();
  JsonObject hardware = result["hardware"].to<JsonObject>();
  hardware["controls"] = board::controls;
  hardware["oled"] = board::oledController;
  hardware["width"] = 128;
  hardware["height"] = board::oledHeight;
  hardware["buzzerPreview"] = true;
  result["settings"] = values.as<JsonObjectConst>();
  JsonObject links = result["radios"].to<JsonObject>();
  links["esp"] = radio.espReady;
  links["nrf"] = radio.nrfReady;
  links["espSent"] = radio.sent[0];
  links["nrfSent"] = radio.sent[1];
  links["espFailed"] = radio.failed[0];
  links["nrfFailed"] = radio.failed[1];
  result["pairSeconds"] = pairing() && !reached(now, pairUntil) ? (pairUntil - now + 999) / 1000 : 0;
  auto peers = result["nearby"].to<JsonArray>();
  for (auto& peer : nearby) {
    JsonObject row = peers.add<JsonObject>();
    row["mac"] = macText(peer.mac.data());
    row["name"] = peer.name;
    row["code"] = pairCode(peer);
    row["confirmed"] = chosen == peer.mac && chosenChallenge == peer.challenge;
  }
  auto people = result["contacts"].to<JsonArray>();
  for (auto& contact : contacts) jsonContact(people.add<JsonObject>(), contact);
  auto history = result["messages"].to<JsonArray>();
  for (auto& message : messages) jsonMessage(history.add<JsonObject>(), message);
}
