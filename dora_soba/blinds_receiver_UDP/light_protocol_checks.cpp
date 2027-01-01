#include "light_protocol.h"

// Compile-time regressions: Arduino builds this translation unit with the
// sketch. No runtime code or radio transmissions are produced by these tests.
namespace {
using LightRtl::Packet;

constexpr bool validWrite(const Packet &packet) {
  return packet.size >= 5 && packet.size <= sizeof(packet.bytes) &&
         packet.bytes[0] == 0x4B &&
         packet.size == static_cast<size_t>(packet.bytes[2]) + 5 &&
         packet.bytes[packet.size - 1] == 0x0D;
}

constexpr bool allDutiesRoundTrip() {
  for (unsigned duty = 0; duty <= 4095; ++duty) {
    const Packet packet = LightRtl::initialDuty(static_cast<uint16_t>(duty));
    if (!validWrite(packet) || packet.size != 6 || packet.bytes[1] != 0 ||
        packet.bytes[2] != 1 || packet.bytes[4] > 0x0F ||
        (packet.bytes[3] | (unsigned(packet.bytes[4]) << 8)) != duty) {
      return false;
    }
  }
  return true;
}

constexpr bool checkMask(uint8_t address, uint64_t mask, uint64_t value) {
  const Packet packet = LightRtl::maskedWrite(address, mask, value);
  if (!validWrite(packet) || packet.size != 20 || packet.bytes[1] != address ||
      packet.bytes[2] != 15) {
    return false;
  }
  // Decode each bit according to the RTL's byte-address/channel mapping.
  for (unsigned channel = 0; channel < 64; ++channel) {
    if (((packet.bytes[3 + channel / 8] >> (channel % 8)) & 1) != ((mask >> channel) & 1) ||
        ((packet.bytes[11 + channel / 8] >> (channel % 8)) & 1) != ((value >> channel) & 1)) {
      return false;
    }
  }
  return true;
}

constexpr bool allChannels() {
  for (unsigned channel = 0; channel < 64; ++channel) {
    const uint64_t bit = uint64_t(1) << channel;
    if (!checkMask(0x02, bit, bit) || !checkMask(0x02, bit, 0) ||
        !checkMask(0x12, bit, bit) || !checkMask(0x22, bit, bit)) {
      return false;
    }
  }
  return true;
}

constexpr Packet half = LightRtl::initialDuty(2048);
constexpr Packet saturated = LightRtl::initialDuty(65535);
constexpr Packet example = LightRtl::initialDuty(0xABC);
constexpr Packet read = LightRtl::readEnables();
constexpr uint8_t allOff[] = {0x87, 0, 0, 0, 0, 0, 0, 0, 0, 0x6D};
constexpr uint8_t allOn[] = {0x87, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x6D};
constexpr uint8_t badHeader[] = {0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0x6D};
constexpr uint8_t badTrailer[] = {0x87, 0, 0, 0, 0, 0, 0, 0, 0, 0x00};
// Response markers inside data are ordinary register values, not delimiters.
constexpr uint8_t markerData[] = {0x87, 0x87, 0x6D, 0, 0, 0, 0, 0, 0, 0x6D};

constexpr bool enableReadbackChannels() {
  for (unsigned channel = 0; channel < 64; ++channel) {
    uint8_t bytes[] = {0x87, 0, 0, 0, 0, 0, 0, 0, 0, 0x6D};
    bytes[1 + channel / 8] = uint8_t(1U << (channel % 8));
    const LightRtl::EnableReply reply = LightRtl::decodeEnables(bytes, sizeof(bytes));
    const uint64_t bit = uint64_t(1) << channel;
    if (!reply.valid || reply.enabled != bit || !LightRtl::groupIsOn(reply.enabled, bit) ||
        LightRtl::groupIsOn(reply.enabled, ~bit)) return false;
  }
  return true;
}

static_assert(read.size == 3 && read.bytes[0] == 0xB4 && read.bytes[1] == 0x0A && read.bytes[2] == 7,
              "Enable read request must be B4 0A 07, without a terminator");
static_assert(enableReadbackChannels(), "Enable reply endian/channel mapping");
static_assert(LightRtl::decodeEnables(allOff, sizeof(allOff)).valid &&
              LightRtl::decodeEnables(allOff, sizeof(allOff)).enabled == 0, "OFF readback");
static_assert(LightRtl::decodeEnables(allOn, sizeof(allOn)).valid &&
              LightRtl::decodeEnables(allOn, sizeof(allOn)).enabled == UINT64_MAX, "ON readback");
static_assert(!LightRtl::decodeEnables(nullptr, 10).valid &&
              !LightRtl::decodeEnables(allOff, 0).valid &&
              !LightRtl::decodeEnables(allOff, 9).valid &&
              !LightRtl::decodeEnables(allOff, 11).valid, "Reject missing/truncated/oversized responses");
static_assert(!LightRtl::decodeEnables(badHeader, 10).valid &&
              !LightRtl::decodeEnables(badTrailer, 10).valid, "Reject bad response framing");
static_assert(LightRtl::decodeEnables(markerData, 10).enabled == 0x6D87,
              "Markers inside response payload must not split the frame");
static_assert(LightRtl::groupIsOn(0x1000, 0x0000000020701000ULL), "Partial group counts as ON");
static_assert(!LightRtl::groupIsOn(0x1000, 0x0000002208000000ULL), "Other group's bits do not change state");
static_assert(!LightRtl::groupIsOn(UINT64_MAX, 0), "Empty group is OFF");
static_assert(LightRtl::ENABLE_MASK == 0x02 && LightRtl::INCREMENT_MASK == 0x12 &&
              LightRtl::DECREMENT_MASK == 0x22, "RTL register map changed");
static_assert(allDutiesRoundTrip(), "Initial-duty frame must encode every 12-bit value");
static_assert(half.bytes[3] == 0x00 && half.bytes[4] == 0x08, "Half duty byte order");
static_assert(example.bytes[3] == 0xBC && example.bytes[4] == 0x0A, "12-bit duty byte order");
static_assert(saturated.bytes[3] == 0xFF && saturated.bytes[4] == 0x0F, "Duty must saturate");
static_assert(allChannels(), "Mask and value channel mapping must match RTL");
static_assert(checkMask(0x02, UINT64_MAX, 0), "All-off packet");
static_assert(checkMask(0x02, 0x0000000020701000ULL, 0x0000000020701000ULL), "Light group one");
static_assert(checkMask(0x02, 0x0000002208000000ULL, 0x0000002208000000ULL), "Light group two");
} // namespace