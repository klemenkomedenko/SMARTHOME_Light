#pragma once
#include <stddef.h>
#include <stdint.h>

namespace BridgeRtl {
constexpr size_t MAX_COMMAND = 260; // 4B addr FF + 256 data + 0D
constexpr size_t MAX_REPLY = 258;   // 87 + 256 data + 6D
constexpr size_t ESPNOW_LIMIT = 250; // Compatible with ESP-NOW v1 peers

struct CommandInfo {
  bool valid;
  size_t replySize; // Zero for writes: current RTL does not acknowledge writes
};

constexpr CommandInfo inspect(const uint8_t *data, size_t size, bool espNow) {
  if (data == nullptr || size < 3 || size > MAX_COMMAND ||
      (espNow && size > ESPNOW_LIMIT)) return {false, 0};
  if (data[0] == 0x4B) {
    return {size == size_t(data[2]) + 5 && data[size - 1] == 0x0D, 0};
  }
  if (data[0] == 0xB4 && size == 3) {
    const size_t replySize = size_t(data[2]) + 3;
    return { !espNow || replySize <= ESPNOW_LIMIT, replySize };
  }
  return {false, 0};
}

constexpr bool validReply(const uint8_t *data, size_t size, size_t expected) {
  return data != nullptr && expected >= 3 && expected <= MAX_REPLY &&
         size == expected && data[0] == 0x87 && data[size - 1] == 0x6D;
}
} // namespace BridgeRtl