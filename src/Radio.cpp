#include "Radio.h"
#include "Board.h"

#include <SPI.h>
#include <WiFi.h>
#include <algorithm>
#include <esp_mac.h>
#include <esp_now.h>
#include <esp_random.h>
#include <esp_wifi.h>
#include <mbedtls/gcm.h>

namespace {
QueueHandle_t radioInbox;
constexpr uint8_t Pipe[5] = {0xC6, 0x91, 0x32, 0xAD, 0xE7};
constexpr unsigned FragmentData = 22;
constexpr unsigned FragmentCount = (FrameMax + FragmentData - 1) / FragmentData;
constexpr int NonceOffset = 14;
}

bool sameMac(const uint8_t* first, const uint8_t* second) { return memcmp(first, second, 6) == 0; }

String hexText(const uint8_t* bytes, size_t count) {
  const char alphabet[] = "0123456789ABCDEF";
  String result;
  result.reserve(count * 2);
  for (size_t i = 0; i < count; ++i) {
    result += alphabet[bytes[i] >> 4];
    result += alphabet[bytes[i] & 15];
  }
  return result;
}

bool parseHex(const String& value, uint8_t* bytes, size_t count) {
  if (value.length() != count * 2) return false;
  auto nibble = [](char c) { if (c >= '0' && c <= '9') return c - '0'; c |= 32; return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
  for (size_t i = 0; i < count; ++i) {
    int a = nibble(value[2 * i]), b = nibble(value[2 * i + 1]);
    if (a < 0 || b < 0) return false;
    bytes[i] = (a << 4) | b;
  }
  return true;
}

String macText(const uint8_t* mac) {
  String compact = hexText(mac, 6);
  String text;
  for (int i = 0; i < 12; i += 2) {
    if (i) text += ':';
    text += compact.substring(i, i + 2);
  }
  return text;
}

bool parseMac(const String& value, Mac& mac) {
  String compact = value;
  compact.trim();
  if (compact.length() == 17) {
    char delimiter = compact[2];
    if (delimiter != ':' && delimiter != '-') return false;
    for (int i = 2; i < 17; i += 3) if (compact[i] != delimiter) return false;
    compact.replace(String(delimiter), "");
  }
  return parseHex(compact, mac.data(), mac.size()) && !(mac[0] & 1) && mac != Mac{};
}

void Radio::begin() {
  incoming = xQueueCreate(16, sizeof(Frame));
  radioInbox = incoming;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  WiFi.setSleep(false);
  esp_read_mac(address.data(), ESP_MAC_WIFI_STA);
  espReady = incoming && esp_now_init() == ESP_OK;
  if (espReady) {
    esp_now_peer_info_t peer{};
    memcpy(peer.peer_addr, AllNodes, sizeof(AllNodes));
    peer.ifidx = WIFI_IF_STA;
    espReady = esp_now_add_peer(&peer) == ESP_OK && esp_now_register_recv_cb(espReceive) == ESP_OK;
  }
  SPI.begin(board::sck, board::miso, board::mosi, board::csn);
  nrfReady = module.begin(board::ce, board::csn);
  if (nrfReady) {
    module.setAutoAck(false);
    module.enableDynamicPayloads();
    module.setCRCLength(RF24_CRC_16);
    module.openReadingPipe(1, Pipe);
    module.startListening();
  }
}

bool Radio::configure(int espChannel, int espPower, int channel, int rate, int power) {
  bool ok = true;
  if (espReady) {
    ok = esp_wifi_set_channel(espChannel, WIFI_SECOND_CHAN_NONE) == ESP_OK;
    ok = esp_wifi_set_max_tx_power(espPower) == ESP_OK && ok;
  }
  if (nrfReady) {
    const rf24_datarate_e rates[] = {RF24_250KBPS, RF24_1MBPS, RF24_2MBPS};
    module.stopListening();
    module.setChannel(channel);
    ok = module.setDataRate(rates[rate]) && ok;
    module.setPALevel(power);
    module.startListening();
  }
  return ok;
}

void Radio::espReceive(const esp_now_recv_info* info, const uint8_t* data, int length) {
  if (!radioInbox || length < HeaderLength + 16 || length > FrameMax || !data || !info) return;
  if (!sameMac(info->src_addr, data + 2)) return;
  Frame frame{};
  frame.length = length;
  frame.link = Esp;
  memcpy(frame.bytes, data, length);
  xQueueSend(radioInbox, &frame, 0);
}

bool Radio::send(const Frame& frame, Link link) {
  if (link == Esp) {
    if (!espReady) return false;
    bool ok = esp_now_send(AllNodes, frame.bytes, frame.length) == ESP_OK;
    ++(ok ? sent[0] : failed[0]);
    return ok;
  }
  if (!nrfReady || txCount == sizeof(jobs) / sizeof(jobs[0])) return false;
  jobs[(txHead + txCount) % (sizeof(jobs) / sizeof(jobs[0]))] = {frame, 0};
  ++txCount;
  return true;
}

bool Radio::receive(Frame& frame) { return incoming && xQueueReceive(incoming, &frame, 0) == pdTRUE; }

void Radio::readNrf(uint32_t now, unsigned timeout) {
  for (unsigned n = 0; n < 3 && module.available(); ++n) {
    uint8_t packet[32];
    unsigned size = module.getDynamicPayloadSize();
    if (!size || size > sizeof(packet)) { module.flush_rx(); break; }
    module.read(packet, size);
    if (size <= 10) continue;
    unsigned index = packet[8], count = packet[9], length = size - 10;
    if (!count || count > FragmentCount || index >= count || (index + 1 < count && length != FragmentData) ||
        index * FragmentData + length > FrameMax) continue;
    Assembly* freeSlot = nullptr;
    Assembly* match = nullptr;
    for (auto& slot : assemblies) {
      if (slot.count && now - slot.last > timeout) slot.count = 0;
      if (!slot.count && !freeSlot) freeSlot = &slot;
      if (slot.count && memcmp(slot.id, packet, 8) == 0) match = &slot;
    }
    if (!match) {
      if (!freeSlot) continue;
      match = freeSlot;
      match->count = count;
      match->mask = 0;
      match->length = 0;
      memcpy(match->id, packet, 8);
    }
    if (match->count != count) continue;
    match->last = now;
    memcpy(match->frame.bytes + index * FragmentData, packet + 10, length);
    match->mask |= 1 << index;
    if (index + 1 == count) match->length = index * FragmentData + length;
    if (match->mask == (1u << count) - 1) {
      match->frame.length = match->length;
      match->frame.link = Nrf;
      if (incoming && match->length >= HeaderLength + 16 &&
          memcmp(match->frame.bytes + NonceOffset, packet, 8) == 0) xQueueSend(incoming, &match->frame, 0);
      match->count = 0;
    }
  }
}

void Radio::tick(uint32_t now, unsigned spacing, unsigned timeout) {
  if (!nrfReady) return;
  readNrf(now, timeout);
  if (!txCount || static_cast<int32_t>(now - nextFragment) < 0) return;
  auto& job = jobs[txHead];
  unsigned offset = job.next * FragmentData;
  unsigned bytes = std::min<unsigned>(FragmentData, job.frame.length - offset);
  uint8_t packet[32];
  memcpy(packet, job.frame.bytes + NonceOffset, 8);
  packet[8] = job.next++;
  packet[9] = (job.frame.length + FragmentData - 1) / FragmentData;
  memcpy(packet + 10, job.frame.bytes + offset, bytes);
  module.stopListening();
  module.openWritingPipe(Pipe);
  bool ok = module.write(packet, 10 + bytes);
  module.startListening();
  nextFragment = now + spacing;
  if (!ok || job.next == packet[9]) {
    ++(ok ? sent[1] : failed[1]);
    txHead = (txHead + 1) % (sizeof(jobs) / sizeof(jobs[0]));
    --txCount;
  }
}

bool seal(Frame& frame, PacketType type, const uint8_t* source, const uint8_t* target,
          const uint8_t* body, size_t length, const uint8_t* key) {
  if (length > MaxText) return false;
  frame.bytes[0] = 1;
  frame.bytes[1] = static_cast<uint8_t>(type);
  memcpy(frame.bytes + 2, source, 6);
  memcpy(frame.bytes + 8, target, 6);
  esp_fill_random(frame.bytes + NonceOffset, 12);
  mbedtls_gcm_context context;
  mbedtls_gcm_init(&context);
  int error = mbedtls_gcm_setkey(&context, MBEDTLS_CIPHER_ID_AES, key, 256);
  if (!error) error = mbedtls_gcm_crypt_and_tag(&context, MBEDTLS_GCM_ENCRYPT, length,
      frame.bytes + NonceOffset, 12, frame.bytes, HeaderLength, body, frame.bytes + HeaderLength,
      16, frame.bytes + HeaderLength + length);
  mbedtls_gcm_free(&context);
  frame.length = HeaderLength + length + 16;
  return error == 0;
}

bool openFrame(const Frame& frame, uint8_t* body, size_t& length, const uint8_t* key) {
  if (frame.length < HeaderLength + 16 || frame.length > FrameMax || frame.bytes[0] != 1) return false;
  length = frame.length - HeaderLength - 16;
  mbedtls_gcm_context context;
  mbedtls_gcm_init(&context);
  int error = mbedtls_gcm_setkey(&context, MBEDTLS_CIPHER_ID_AES, key, 256);
  if (!error) error = mbedtls_gcm_auth_decrypt(&context, length, frame.bytes + NonceOffset, 12,
      frame.bytes, HeaderLength, frame.bytes + HeaderLength + length, 16, frame.bytes + HeaderLength, body);
  mbedtls_gcm_free(&context);
  return error == 0;
}
