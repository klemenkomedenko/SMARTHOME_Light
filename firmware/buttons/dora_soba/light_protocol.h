#pragma once

#include <stddef.h>
#include <stdint.h>

// Raw UART frames carried unchanged inside ESP-NOW packets.
// Forward size bytes, NOT sizeof(Packet).
namespace LightRtl {
constexpr uint8_t WRITE = 0x4B;
constexpr uint8_t EOP = 0x0D;
constexpr uint8_t INITIAL_DUTY = 0x00;
constexpr uint8_t ENABLE_MASK = 0x02;
constexpr uint8_t INCREMENT_MASK = 0x12;
constexpr uint8_t DECREMENT_MASK = 0x22;
constexpr uint16_t MAX_DUTY = 0x0FFF;
constexpr size_t ENABLE_REPLY_SIZE = 10;

struct Packet {
  uint8_t bytes[20];
  size_t size;
};

// Read the eight persistent enable registers (not the write masks).
constexpr Packet readEnables() {
  Packet packet = {};
  packet.size = 3;
  packet.bytes[0] = 0xB4;
  packet.bytes[1] = 0x0A;
  packet.bytes[2] = 7; // Eight reply data bytes
  return packet;
}

struct EnableReply {
  bool valid;
  uint64_t enabled;
};

constexpr EnableReply decodeEnables(const uint8_t *bytes, size_t size) {
  if (bytes == nullptr || size != ENABLE_REPLY_SIZE ||
      bytes[0] != 0x87 || bytes[9] != 0x6D) {
    return {false, 0};
  }
  uint64_t enabled = 0;
  for (size_t i = 0; i < 8; ++i) {
    enabled |= uint64_t(bytes[1 + i]) << (8 * i);
  }
  return {true, enabled};
}

// A partly enabled group is ON, so a tap can turn the whole group off.
// This reports the enable state, not whether nonzero PWM duty is being emitted.
constexpr bool groupIsOn(uint64_t enabled, uint64_t mask) {
  return (enabled & mask) != 0;
}

// Global to one FPGA. Disabled channels load this value; enabled channels
// retain their duty. Configure it before enabling channels.
constexpr Packet initialDuty(uint16_t duty) {
  Packet packet = {};
  const uint16_t bounded = duty > MAX_DUTY ? MAX_DUTY : duty;
  packet.size = 6;
  packet.bytes[0] = WRITE;
  packet.bytes[1] = INITIAL_DUTY;
  packet.bytes[2] = 1; // Two data bytes, length encoded as N-1
  packet.bytes[3] = static_cast<uint8_t>(bounded);
  packet.bytes[4] = static_cast<uint8_t>(bounded >> 8);
  packet.bytes[5] = EOP;
  return packet;
}

// Values are bitmaps, NOT duty magnitudes. An increment/decrement value bit
// requests exactly one step. Serialize explicitly in little-endian order.
constexpr Packet maskedWrite(uint8_t address, uint64_t mask, uint64_t value) {
  Packet packet = {};
  packet.size = 20;
  packet.bytes[0] = WRITE;
  packet.bytes[1] = address;
  packet.bytes[2] = 15;
  for (size_t i = 0; i < 8; ++i) {
    packet.bytes[3 + i] = static_cast<uint8_t>(mask >> (8 * i));
    packet.bytes[11 + i] = static_cast<uint8_t>(value >> (8 * i));
  }
  packet.bytes[19] = EOP;
  return packet;
}
} // namespace LightRtl