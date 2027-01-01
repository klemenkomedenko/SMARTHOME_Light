#include "bridge_protocol.h"
#include "light_protocol.h"

namespace {
constexpr auto duty = LightRtl::initialDuty(2048);
constexpr auto enable = LightRtl::maskedWrite(0x02, UINT64_MAX, UINT64_MAX);
constexpr auto read = LightRtl::readEnables();
static_assert(BridgeRtl::inspect(duty.bytes, duty.size, true).valid, "Accept six-byte initial duty");
static_assert(BridgeRtl::inspect(enable.bytes, enable.size, true).valid, "Accept 20-byte mask write");
static_assert(BridgeRtl::inspect(enable.bytes, enable.size, true).replySize == 0, "Writes have no reply");
static_assert(BridgeRtl::inspect(read.bytes, read.size, true).valid &&
              BridgeRtl::inspect(read.bytes, read.size, true).replySize == 10, "Readback sender compatibility");

constexpr bool checkAllLengths() {
  for (unsigned length = 0; length < 256; ++length) {
    uint8_t request[] = {0xB4, 0xF0, uint8_t(length)};
    const auto udp = BridgeRtl::inspect(request, sizeof(request), false);
    const auto radio = BridgeRtl::inspect(request, sizeof(request), true);
    if (!udp.valid || udp.replySize != length + 3 || radio.valid != (length <= 247)) return false;

    uint8_t write[BridgeRtl::MAX_COMMAND] = {};
    write[0] = 0x4B;
    write[1] = 0x00;
    write[2] = uint8_t(length);
    const size_t size = length + 5;
    write[size - 1] = 0x0D;
    if (!BridgeRtl::inspect(write, size, false).valid ||
        BridgeRtl::inspect(write, size, true).valid != (size <= 250) ||
        BridgeRtl::inspect(write, size - 1, false).valid) return false;

    uint8_t reply[BridgeRtl::MAX_REPLY] = {};
    reply[0] = 0x87;
    reply[length + 2] = 0x6D;
    if (!BridgeRtl::validReply(reply, length + 3, length + 3) ||
        BridgeRtl::validReply(reply, length + 2, length + 3)) return false;
  }
  return true;
}

constexpr uint8_t wrongWrite[] = {0x4B, 0, 2, 0, 8, 0x0D}; // Old wrong length
constexpr uint8_t wrongEop[] = {0x4B, 0, 0, 1, 0x6D};
constexpr uint8_t paddedRead[] = {0xB4, 0x0A, 7, 0x0D};
constexpr uint8_t unknown[] = {0xFF, 0, 0};
constexpr uint8_t reply[] = {0x87, 0x87, 0x6D, 0x0D, 0, 0, 0, 0, 0, 0x6D};
constexpr uint8_t badReply[] = {0x87, 0, 0, 0, 0, 0, 0, 0, 0, 0x0D};
static_assert(checkAllLengths(), "All lengths and transport limits must match RTL");
static_assert(!BridgeRtl::inspect(nullptr, 3, false).valid &&
              !BridgeRtl::inspect(read.bytes, 2, false).valid, "Reject null/short input");
static_assert(!BridgeRtl::inspect(wrongWrite, sizeof(wrongWrite), false).valid &&
              !BridgeRtl::inspect(wrongEop, sizeof(wrongEop), false).valid &&
              !BridgeRtl::inspect(paddedRead, sizeof(paddedRead), false).valid &&
              !BridgeRtl::inspect(unknown, sizeof(unknown), false).valid, "Reject malformed commands");
static_assert(BridgeRtl::validReply(reply, sizeof(reply), 10), "Embedded markers are payload");
static_assert(!BridgeRtl::validReply(badReply, sizeof(badReply), 10) &&
              !BridgeRtl::validReply(reply, 9, 10) &&
              !BridgeRtl::validReply(reply, 10, 9) &&
              !BridgeRtl::validReply(nullptr, 10, 10), "Never route incomplete or malformed replies");
} // namespace