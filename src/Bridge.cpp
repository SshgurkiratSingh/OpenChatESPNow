#include "Bridge.h"

#include <BLEDevice.h>
#include <BLESecurity.h>
#include <atomic>

namespace {
constexpr char ServiceId[] = "a97ac800-2776-4c82-b812-405ab8b54b00";
constexpr char WriteId[] = "a97ac801-2776-4c82-b812-405ab8b54b00";
constexpr char NotifyId[] = "a97ac802-2776-4c82-b812-405ab8b54b00";
constexpr unsigned ChunkBytes = 16;
constexpr unsigned MaxRequest = 4096;
constexpr unsigned MaxResponse = 16384;
constexpr uint8_t Marker = 0x4F;
constexpr uint8_t Version = 1;
constexpr uint8_t Start = 1;
constexpr uint8_t End = 2;
constexpr uint16_t Idle = 0xffff;

BLEServer* server;
BLECharacteristic* outgoing;
BLEAdvertising* advertising;
QueueHandle_t inbox;
std::atomic<uint16_t> connection{Idle};
std::atomic<uint32_t> generation{0};
std::atomic<bool> authenticated{false};
std::atomic<int> pin{-1};
uint32_t advertisingUntil = 0;
uint32_t seenGeneration = 0;
uint32_t nextSend = 0;
bool notificationAccepted = false;
unsigned notifyErrors = 0;
String reply;
size_t sent = 0;
String request;
bool assembling = false;
uint8_t sequence = 0, outgoingSequence = 0;
uint32_t lastChunk = 0;

struct Chunk {
  uint32_t generation;
  uint8_t length;
  uint8_t data[20];
};

class ServerEvents : public BLEServerCallbacks {
  using BLEServerCallbacks::onConnect;
  using BLEServerCallbacks::onDisconnect;
  void onConnect(BLEServer* server, ble_gap_conn_desc* peer) override {
    uint16_t empty = Idle;
    if (!connection.compare_exchange_strong(empty, peer->conn_handle)) {
      server->disconnect(peer->conn_handle);
      return;
    }
    ++generation;
  }
  void onDisconnect(BLEServer*, ble_gap_conn_desc* peer) override {
    if (connection.load() != peer->conn_handle) return;
    authenticated = false;
    pin = -1;
    ++generation;
    connection = Idle;
  }
};

class SecurityEvents : public BLESecurityCallbacks {
  using BLESecurityCallbacks::onAuthenticationComplete;
  void onPassKeyNotify(uint32_t value) override { pin = value; }
  bool onSecurityRequest() override { return connection.load() != Idle; }
  bool onConfirmPIN(uint32_t) override { return false; }
  void onAuthenticationComplete(ble_gap_conn_desc* peer, int status) override {
    if (!peer || peer->conn_handle != connection.load()) return;
    pin = -1;
    authenticated = status == 0 && peer->sec_state.encrypted && peer->sec_state.authenticated;
    if (!authenticated && connection.load() != Idle) server->disconnect(connection.load());
  }
};

class Writes : public BLECharacteristicCallbacks {
  using BLECharacteristicCallbacks::onWrite;
  void onWrite(BLECharacteristic* characteristic, ble_gap_conn_desc* peer) override {
    if (!authenticated || !peer || connection.load() != peer->conn_handle || !inbox) return;
    auto value = characteristic->getValue();
    if (value.length() < 5 || value.length() > 20) return;
    Chunk chunk{};
    chunk.generation = generation;
    chunk.length = value.length();
    memcpy(chunk.data, value.c_str(), chunk.length);
    xQueueSend(inbox, &chunk, 0);
  }
};

ServerEvents serverEvents;
SecurityEvents securityEvents;
Writes writes;
class Notifications : public BLECharacteristicCallbacks {
  void onStatus(BLECharacteristic*, Status result, uint32_t) override {
    notificationAccepted = result == SUCCESS_NOTIFY;
  }
};
Notifications notifications;

void respond(Node& node, uint32_t now) {
  JsonDocument input, output;
  if (deserializeJson(input, request, DeserializationOption::NestingLimit(5)) || !input["id"].is<uint32_t>()) return;
  output["id"] = input["id"];
  String op = input["op"] | "";
  Mac peer;
  bool validPeer = parseMac(input["mac"] | "", peer);
  bool isBroadcast = strcmp(input["mac"] | "", "FF:FF:FF:FF:FF:FF") == 0;
  if (isBroadcast) memcpy(peer.data(), AllNodes, peer.size());
  bool ok = false;
  if (op == "state.get") {
    ok = true;
    if (input["revision"].is<uint32_t>() && input["revision"].as<uint32_t>() == node.revision) output["unchanged"] = true;
    else node.snapshot(output["state"].to<JsonObject>(), now);
  } else if (op == "message.send" && (validPeer || isBroadcast) && input["body"].is<const char*>()) {
    String messageId;
    JsonString body = input["body"].as<JsonString>();
    ok = body.size() == strlen(body.c_str()) && node.queueMessage(peer, body.c_str(), messageId);
    if (ok) output["messageId"] = messageId;
  } else if (op == "chat.read" && (validPeer || isBroadcast)) {
    node.markRead(peer);
    ok = true;
  } else if (op == "contact.save" && validPeer) {
    ok = node.saveContact(peer, input["name"] | "");
  } else if (op == "contact.remove" && validPeer) {
    ok = node.removeContact(peer);
  } else if (op == "pair.start") {
    ok = node.startPair(now);
  } else if (op == "pair.confirm" && validPeer) {
    for (const auto& candidate : node.nearby) if (candidate.mac == peer && node.pairCode(candidate) == (input["code"] | "")) {
      ok = node.confirmPair(peer);
      break;
    }
  } else if (op == "pair.stop") {
    node.stopPair();
    ok = true;
  } else if (op == "settings.patch") {
    ok = node.change(input["values"].as<JsonObjectConst>());
  } else if (op == "buzzer.test" && node.get("buzzerEnabled")) {
    node.sound(Sound::Preview);
    ok = true;
  }
  output["ok"] = ok;
  if (!ok) output["error"] = op == "message.send" ? "Check the group key, radio mode, recipient, message length and outbox."
                                                 : "The handheld could not apply that command.";
  reply = "";
  serializeJson(output, reply);
  if (reply.length() > MaxResponse) {
    output.remove("state");
    output["ok"] = false;
    output["error"] = "Handheld response exceeds BLE limit.";
    reply = "";
    serializeJson(output, reply);
  }
  sent = 0;
  notifyErrors = 0;
  outgoingSequence = 0;
}
}

void bridge::begin(const String& name) {
  inbox = xQueueCreate(32, sizeof(Chunk));
  if (!inbox) return;
  BLEDevice::init(name);
  BLESecurity::setCapability(ESP_IO_CAP_OUT);
  BLESecurity::setAuthenticationMode(false, true, true);
  BLESecurity::setKeySize(16);
  BLESecurity::setForceAuthentication(true);
  BLESecurity::regenPassKeyOnConnect(true);
  BLEDevice::setSecurityCallbacks(&securityEvents);
  server = BLEDevice::createServer();
  server->setCallbacks(&serverEvents);
  server->advertiseOnDisconnect(false);
  auto* service = server->createService(ServiceId);
  auto* input = service->createCharacteristic(WriteId, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_AUTHEN);
  input->setCallbacks(&writes);
  outgoing = service->createCharacteristic(NotifyId, BLECharacteristic::PROPERTY_NOTIFY | BLECharacteristic::PROPERTY_READ_AUTHEN);
  outgoing->setCallbacks(&notifications);
  service->start();
  advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(ServiceId);
  advertising->setScanResponse(true);
}

void bridge::toggle(Node& node) {
  if (!advertising) return;
  if (connection.load() != Idle) {
    server->disconnect(connection.load());
  } else if (advertisingUntil) {
    advertising->stop();
    advertisingUntil = 0;
  } else if (advertising->start()) {
    advertisingUntil = millis() + node.get("bleWindow") * 1000;
  }
}

bool bridge::connected() { return authenticated; }
bool bridge::discoverable() { return advertisingUntil != 0; }
int bridge::passkey() { return pin; }

void bridge::tick(Node& node, uint32_t now) {
  if (!inbox) return;
  if (advertisingUntil && (connection.load() != Idle || static_cast<int32_t>(now - advertisingUntil) >= 0)) {
    advertisingUntil = 0;
    advertising->stop();
  }
  if (seenGeneration != generation.load()) {
    seenGeneration = generation;
    request = reply = "";
    assembling = false;
  }
  if (!authenticated) return;
  if (reply.length() && static_cast<int32_t>(now - nextSend) >= 0) {
    uint8_t packet[20] = {Marker, Version, uint8_t(sent == 0 ? Start : 0), outgoingSequence};
    size_t size = min<size_t>(ChunkBytes, reply.length() - sent);
    memcpy(packet + 4, reply.c_str() + sent, size);
    if (sent + size == reply.length()) packet[2] |= End;
    outgoing->setValue(packet, size + 4);
    notificationAccepted = false;
    outgoing->notify();
    if (notificationAccepted) {
      sent += size;
      ++outgoingSequence;
      notifyErrors = 0;
      if (sent == reply.length()) reply = "";
    } else if (++notifyErrors >= 20) {
      reply = "";
    }
    nextSend = now + (notificationAccepted ? 8 : 20);
  }
  if (assembling && now - lastChunk > 2000) { assembling = false; request = ""; }
  Chunk chunk;
  for (int i = 0; i < 8 && !reply.length() && xQueueReceive(inbox, &chunk, 0) == pdTRUE; ++i) {
    auto* bytes = chunk.data;
    if (chunk.generation != seenGeneration || bytes[0] != Marker || bytes[1] != Version || (bytes[2] & ~3)) continue;
    if (bytes[2] & Start) {
      request = "";
      assembling = bytes[3] == 0;
      sequence = 0;
    }
    if (!assembling || bytes[3] != sequence++ || request.length() + chunk.length - 4 > MaxRequest ||
        memchr(bytes + 4, 0, chunk.length - 4) ||
        !request.concat(reinterpret_cast<char*>(bytes + 4), chunk.length - 4)) {
      assembling = false;
      request = "";
      continue;
    }
    lastChunk = now;
    if (bytes[2] & End) {
      respond(node, now);
      assembling = false;
      request = "";
    }
  }
}
