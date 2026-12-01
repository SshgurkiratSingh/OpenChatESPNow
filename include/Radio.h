#pragma once

#include <Arduino.h>
#include <RF24.h>
#include <array>

struct esp_now_recv_info;

constexpr uint8_t AllNodes[6] = {255, 255, 255, 255, 255, 255};
constexpr size_t HeaderLength = 26;
constexpr size_t MaxText = 140;
constexpr size_t FrameMax = HeaderLength + MaxText + 16;
enum class PacketType : uint8_t { Message = 1, Ack, Discovery, PairAccept };
enum Link : uint8_t { Esp = 1, Nrf = 2 };
using Mac = std::array<uint8_t, 6>;
using Nonce = std::array<uint8_t, 12>;

struct Frame {
  uint8_t bytes[FrameMax];
  uint16_t length;
  Link link;
};

bool sameMac(const uint8_t* first, const uint8_t* second);
String macText(const uint8_t* mac);
bool parseMac(const String& value, Mac& mac);
String hexText(const uint8_t* bytes, size_t count);
bool parseHex(const String& value, uint8_t* bytes, size_t count);

class Radio {
 public:
  void begin();
  bool configure(int espChannel, int espPower, int channel, int rate, int power);
  void tick(uint32_t now, unsigned spacing, unsigned assemblyTimeout);
  bool send(const Frame& frame, Link link);
  bool receive(Frame& frame);
  bool espReady = false;
  bool nrfReady = false;
  Mac address{};
  uint32_t sent[2]{};
  uint32_t failed[2]{};

 private:
  RF24 module;
  struct Job { Frame frame; uint8_t next; };
  struct Assembly {
    uint8_t id[8];
    uint8_t count;
    uint16_t mask;
    uint16_t length;
    uint32_t last;
    Frame frame;
  };
  Job jobs[6]{};
  Assembly assemblies[4]{};
  unsigned txHead = 0;
  unsigned txCount = 0;
  uint32_t nextFragment = 0;
  QueueHandle_t incoming = nullptr;
  static void espReceive(const struct esp_now_recv_info* info, const uint8_t* data, int length);
  void readNrf(uint32_t now, unsigned timeout);
};

bool seal(Frame& frame, PacketType type, const uint8_t* source, const uint8_t* target,
          const uint8_t* body, size_t length, const uint8_t* key);
bool openFrame(const Frame& frame, uint8_t* body, size_t& length, const uint8_t* key);
