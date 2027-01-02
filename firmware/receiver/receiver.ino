// ============================================================
// blinds_bridge_v2 - RECEIVER ESP32 command bridge
//   PC (UDP) / other ESP32 (ESP-NOW)  ->  UART  ->  FPGA
//   FPGA reply (UART)  ->  sent back over the SAME protocol the command came from
// ============================================================

#include <WiFi.h>
#include <Preferences.h>
#include <WiFiUdp.h>
#include <ArduinoOTA.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <stdarg.h>
#include <type_traits>

#include "secrets.h"
#include "bridge_protocol.h"

// ============================================================
// Debug prints
// true:  also every command sent to the FPGA and every reply from it.
// false: only startup messages, connection changes, warnings and errors.
// ============================================================
const bool DEBUG_PRINTS = true;
const int DEBUG_DATA_BYTES = 32; // Longer frames are cut in the print only
const size_t DEBUG_LINE_BYTES = 224;
const size_t SERIAL_TX_BUFFER_BYTES = 4096; // Holds a burst of lines

// ============================================================
// UART to FPGA — adjust pins and baud rate to match your FPGA
// ============================================================
#define FPGA_UART    Serial1
#define FPGA_BAUD    115200
#define FPGA_TX_PIN  8    // ESP32 TX  -> FPGA RX
#define FPGA_RX_PIN  10   // ESP32 RX  <- FPGA TX  (now REQUIRED: replies come in here)

const uint8_t ESPNOW_CHANNEL = 1;
// WiFi is only needed for OTA and UDP. It is searched for in the background, one
// channel at a time, so the radio is never away from the ESP-NOW channel for long.
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 10000;
const unsigned long WIFI_RETRY_MS = 30000;            // Pause after a failed connection
const unsigned long WIFI_SCAN_CHANNEL_MS = 120;       // Time away from ESP-NOW per scan
const unsigned long WIFI_FIRST_SCAN_INTERVAL_MS = 100; // First pass over all channels
const unsigned long WIFI_SCAN_INTERVAL_MS = 5000;     // Every later scan
const unsigned long WIFI_MAX_DEFER_MS = 60000;        // Scan at the latest after this long
const unsigned long WIFI_STATUS_INTERVAL_MS = 30000;
const uint8_t WIFI_CHANNEL_COUNT = 13;
// The last three bytes of the MAC address are added, so every receiver has its own
// name, for example blinds-receiver-84A6D8.
const char OTA_HOSTNAME_PREFIX[] = "blinds-receiver";
char otaHostname[sizeof(OTA_HOSTNAME_PREFIX) + 7] = "";

// UDP port the PC script sends to (must match --port / DEST_PORT in tools/udp_lights)
const uint16_t UDP_PORT = 5000;

// ============================================================
// Current RTL protocol: writes have NO reply. A B4 read replies with
// 87 + (length+1) data bytes + 6D. Markers may also occur inside the data.
// Never split on a marker or return a partial UART response as valid data.
// ============================================================
const unsigned long REPLY_TIMEOUT_MS = 150; // Includes partial/stalled responses
const unsigned long QUEUE_MAX_AGE_MS = 75; // Fits sender's 250 ms response deadline
const unsigned long RECOVERY_IDLE_MS = 150; // Exceeds RTL parser timeout
const unsigned long TRANSACTION_GUARD_MS = 2;

// ============================================================
// BridgeCommand / reply bookkeeping
// ============================================================
enum CmdSource : uint8_t { FROM_NONE = 0, FROM_UDP, FROM_ESPNOW };

struct BridgeCommand {
  CmdSource src = FROM_NONE;
  uint8_t data[BridgeRtl::MAX_COMMAND] = {};
  int len = 0;
  uint8_t ip[4] = {};    // POD for FreeRTOS queue copying; UDP reply address
  uint16_t port = 0;     // UDP: where to send the reply
  uint8_t mac[6] = {0};  // ESP-NOW: where to send the reply
  unsigned long receivedAt = 0;
};

static_assert(std::is_trivially_copyable<BridgeCommand>::value, "Queue items must be byte-copyable");
QueueHandle_t commandQueue = nullptr; // Both transports share one FIFO

BridgeCommand active;                      // command currently waiting for the FPGA answer
bool waitingForReply = false;
unsigned long cmdSentMs = 0;
unsigned long guardStartedAt = 0;
unsigned long guardDurationMs = 0;
size_t expectedReplySize = 0;

uint8_t rxBuf[BridgeRtl::MAX_REPLY];
int rxLen = 0;

uint8_t activeEspNowChannel = ESPNOW_CHANNEL;
bool espNowReady = false;
bool otaEnabled = false;
bool udpStarted = false;
unsigned long lastRadioUseMs = 0;
unsigned long lastEspNowReceiveMs = 0;

enum class WiFiLink : uint8_t { SEARCHING, SCANNING, CONNECTING, CONNECTED };
WiFiLink wifiLink = WiFiLink::SEARCHING;
uint8_t lastWiFiChannel = ESPNOW_CHANNEL; // Where the router was last seen
uint8_t wifiFirstScans = 0;               // Channels done in the first pass
uint8_t wifiSweepChannel = 0;
bool wifiScanKnownNext = true;
unsigned long wifiStepAt = 0;             // Last scan, connection start or status check
unsigned long wifiWaitMs = 0;
unsigned long lastChannelCheckMs = 0;

WiFiUDP udp;

// ============================================================
// Forward declarations
// ============================================================
void setupWiFi();
void serviceWiFi();
bool radioBusy();
uint8_t nextWiFiScanChannel();
void searchWiFiAgain(unsigned long waitMs);
void useEspNowFallbackChannel();
void handleWiFiConnected();
void rememberWiFiChannel(uint8_t channel);
void printEspNowStatus();
void setupOTA();
void debugPrint(const char *format, ...) __attribute__((format(printf, 1, 2)));
void formatBytes(char *text, size_t size, const uint8_t *data, int len);
void formatOrigin(char *text, size_t size, const BridgeCommand &c);
void printCommand(const char *label, const BridgeCommand &c);
void startCommand(const BridgeCommand &c);
void processIncoming();
void handleUdp();
void pollFpga();
void finishReply();
bool sendReply();
void printReadback(bool sent);
void abortCommand(const char *reason);
bool enqueueCommand(const BridgeCommand &c);
void startGuard(unsigned long durationMs);
void onReceive(const esp_now_recv_info_t *info, const uint8_t *data, int len);

// ============================================================
// WiFi / OTA update support
// ============================================================
// Postpones WiFi scans while a command or its reply needs the radio. The quiet time
// is longer than the sender's 100 ms dimming interval, so a scan skips no step.
bool radioBusy() {
  return waitingForReply || uxQueueMessagesWaiting(commandQueue) != 0 || millis() - lastRadioUseMs < 150;
}

void setupWiFi() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(false); // Its scans would take the radio away from ESP-NOW
  Preferences storage;
  if (storage.begin("wifi", true)) { // Fails until a channel has been saved
    const uint8_t channel = storage.getUChar("channel", ESPNOW_CHANNEL);
    if (channel >= 1 && channel <= WIFI_CHANNEL_COUNT) lastWiFiChannel = channel;
    storage.end();
  }
  useEspNowFallbackChannel();
}

// Kept over a restart, so the router is found quickly after a power cut.
void rememberWiFiChannel(uint8_t channel) {
  if (channel == lastWiFiChannel || channel < 1 || channel > WIFI_CHANNEL_COUNT) return;
  lastWiFiChannel = channel;
  Preferences storage;
  if (storage.begin("wifi", false)) {
    storage.putUChar("channel", channel);
    storage.end();
  }
}

// Never blocks. Call from every loop().
void serviceWiFi() {
  const unsigned long now = millis();
  const bool connected = WiFi.status() == WL_CONNECTED;

  if (connected && wifiLink != WiFiLink::CONNECTED) {
    handleWiFiConnected();
    return;
  }

  switch (wifiLink) {
    case WiFiLink::SEARCHING: {
      if (now - lastChannelCheckMs >= 1000) {
        lastChannelCheckMs = now;
        if (WiFi.channel() != ESPNOW_CHANNEL) useEspNowFallbackChannel();
      }
      const unsigned long waited = now - wifiStepAt;
      if (waited < wifiWaitMs || (radioBusy() && waited < WIFI_MAX_DEFER_MS)) return;
      wifiStepAt = now;
      wifiWaitMs = wifiFirstScans < WIFI_CHANNEL_COUNT ? WIFI_FIRST_SCAN_INTERVAL_MS : WIFI_SCAN_INTERVAL_MS;
      // One channel, this network only, also when its name is hidden.
      if (WiFi.scanNetworks(true, true, false, WIFI_SCAN_CHANNEL_MS, nextWiFiScanChannel(), WIFI_SSID) == WIFI_SCAN_RUNNING) {
        wifiLink = WiFiLink::SCANNING;
      }
      return;
    }

    case WiFiLink::SCANNING: {
      const int found = WiFi.scanComplete();
      if (found == WIFI_SCAN_RUNNING) return;
      const int32_t channel = found > 0 ? WiFi.channel(0) : 0;
      WiFi.scanDelete();
      wifiStepAt = now;
      if (channel == 0) {
        wifiLink = WiFiLink::SEARCHING;
        return;
      }
      Serial.printf("WiFi found on channel %d, connecting\n", static_cast<int>(channel));
      wifiLink = WiFiLink::CONNECTING;
      WiFi.setAutoReconnect(true); // Only until connected or timed out
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD, channel);
      return;
    }

    case WiFiLink::CONNECTING:
      if (now - wifiStepAt >= WIFI_CONNECT_TIMEOUT_MS) {
        Serial.printf("WiFi connection failed with status %d\n", WiFi.status());
        wifiFirstScans = WIFI_CHANNEL_COUNT;
        searchWiFiAgain(WIFI_RETRY_MS);
      }
      return;

    case WiFiLink::CONNECTED:
      if (!connected) {
        Serial.println("WiFi connection lost; ESP-NOW continues without it");
        wifiFirstScans = 0;
        searchWiFiAgain(0);
      } else if (now - wifiStepAt >= WIFI_STATUS_INTERVAL_MS) {
        wifiStepAt = now;
        const uint8_t channel = WiFi.channel();
        if (channel != 0 && channel != activeEspNowChannel) {
          Serial.printf("WiFi channel changed from %u to %u\n", activeEspNowChannel, channel);
          activeEspNowChannel = channel;
          rememberWiFiChannel(channel);
        }
        debugPrint("WiFi OK, RSSI: %d dBm", WiFi.RSSI());
        printEspNowStatus();
      }
      return;
  }
}

// First every channel once, starting where the router was last seen. After that
// alternate between that channel and the others.
uint8_t nextWiFiScanChannel() {
  if (wifiFirstScans < WIFI_CHANNEL_COUNT) {
    return (lastWiFiChannel - 1 + wifiFirstScans++) % WIFI_CHANNEL_COUNT + 1;
  }
  wifiScanKnownNext = !wifiScanKnownNext;
  if (!wifiScanKnownNext) return lastWiFiChannel;
  wifiSweepChannel = wifiSweepChannel % WIFI_CHANNEL_COUNT + 1;
  return wifiSweepChannel;
}

void searchWiFiAgain(unsigned long waitMs) {
  WiFi.setAutoReconnect(false);
  esp_wifi_disconnect(); // WiFi.disconnect() does nothing while still connecting
  useEspNowFallbackChannel();
  wifiLink = WiFiLink::SEARCHING;
  wifiStepAt = millis();
  wifiWaitMs = waitMs;
}

// Can fail while WiFi is still stopping; serviceWiFi() then tries again.
void useEspNowFallbackChannel() {
  if (esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE) == ESP_OK) {
    activeEspNowChannel = ESPNOW_CHANNEL;
  }
}

void handleWiFiConnected() {
  WiFi.setAutoReconnect(false);
  wifiLink = WiFiLink::CONNECTED;
  wifiStepAt = millis();
  activeEspNowChannel = WiFi.channel();
  rememberWiFiChannel(activeEspNowChannel);
  Serial.print("WiFi connected, IP address: ");
  Serial.println(WiFi.localIP());
  if (activeEspNowChannel != ESPNOW_CHANNEL) {
    Serial.printf("WARNING: WiFi is on channel %u, not configured channel %u. All ESP-NOW boards must use the same channel.\n",
      activeEspNowChannel, ESPNOW_CHANNEL);
  }
  if (!otaEnabled) setupOTA();
}

void printEspNowStatus() {
  if (!espNowReady) {
    return;
  }

  if (lastEspNowReceiveMs == 0) {
    debugPrint("ESP-NOW listening on channel %u; no packets received yet.", activeEspNowChannel);
  } else {
    debugPrint("ESP-NOW listening on channel %u; last packet %lu ms ago.", activeEspNowChannel, millis() - lastEspNowReceiveMs);
  }
}

void setupOTA() {
  ArduinoOTA.setHostname(otaHostname);
  ArduinoOTA.setPassword(OTA_PASSWORD);

  ArduinoOTA.onStart([]() {
    Serial.println("OTA update started");
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("OTA update finished");
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.print("OTA error: ");
    Serial.println(error);
  });

  ArduinoOTA.begin();
  otaEnabled = true;
}

// ============================================================
// Helpers
// ============================================================
// Prints one line and adds the line end. A line that does not fit in the serial
// buffer is skipped and counted, so debug prints never hold up the bridge.
void debugPrint(const char *format, ...) {
  if (!DEBUG_PRINTS) return;
  static unsigned int skipped = 0;
  char line[DEBUG_LINE_BYTES];
  va_list arguments;
  va_start(arguments, format);
  const int length = vsnprintf(line, sizeof(line), format, arguments);
  va_end(arguments);
  // The reserve covers the line end, the skipped count and the 128-byte UART hardware
  // buffer, which some ESP32 package versions also report as free space.
  if (length < 0 || Serial.availableForWrite() < static_cast<int>(strlen(line)) + 192) {
    ++skipped;
    return;
  }
  if (skipped != 0) {
    Serial.printf("(%u debug lines skipped)\n", skipped);
    skipped = 0;
  }
  Serial.printf("%s\n", line);
}

// "4B 00 02 ", cut after DEBUG_DATA_BYTES or when the text is full.
void formatBytes(char *text, size_t size, const uint8_t *data, int len) {
  size_t used = 0;
  text[0] = '\0';
  for (int i = 0; i < len && i < DEBUG_DATA_BYTES && used + 4 <= size; i++) {
    used += snprintf(text + used, size - used, "%02X ", data[i]);
  }
  if (len > DEBUG_DATA_BYTES) snprintf(text + used, size - used, "... ");
}

// "ESP-NOW 34:CD:B0:00:00:01" or "UDP 192.168.0.20:50000"
void formatOrigin(char *text, size_t size, const BridgeCommand &c) {
  if (c.src == FROM_UDP) {
    snprintf(text, size, "UDP %u.%u.%u.%u:%u", c.ip[0], c.ip[1], c.ip[2], c.ip[3], c.port);
  } else {
    snprintf(text, size, "ESP-NOW %02X:%02X:%02X:%02X:%02X:%02X",
      c.mac[0], c.mac[1], c.mac[2], c.mac[3], c.mac[4], c.mac[5]);
  }
}

// For example: "To FPGA: 4B 00 02 30 75 01 0D from ESP-NOW 34:CD:B0:00:00:01"
void printCommand(const char *label, const BridgeCommand &c) {
  if (!DEBUG_PRINTS) return;
  char bytes[DEBUG_DATA_BYTES * 3 + 5];
  char origin[32];
  formatBytes(bytes, sizeof(bytes), c.data, c.len);
  formatOrigin(origin, sizeof(origin), c);
  debugPrint("%s: %sfrom %s", label, bytes, origin);
}

// ============================================================
// BridgeCommand path:  network -> UART
// ============================================================
void startCommand(const BridgeCommand &c) {
  const BridgeRtl::CommandInfo info = BridgeRtl::inspect(c.data, c.len, c.src == FROM_ESPNOW);
  if (!info.valid) return;
  active = c;
  rxLen = 0;
  expectedReplySize = info.replySize;
  const size_t written = FPGA_UART.write(c.data, c.len);
  FPGA_UART.flush(true); // TX only: never discard an immediately arriving read reply
  if (written != static_cast<size_t>(c.len)) {
    abortCommand("UART short write");
    return;
  }
  cmdSentMs = millis();
  waitingForReply = expectedReplySize != 0;
  if (!waitingForReply) {
    printCommand("To FPGA", active); // A read is printed with its reply instead
    // Never wait 500 ms or invent an FPGA acknowledgement for a write.
    startGuard(TRANSACTION_GUARD_MS);
    active.src = FROM_NONE;
  }
}

bool enqueueCommand(const BridgeCommand &c) {
  if (commandQueue == nullptr ||
      !BridgeRtl::inspect(c.data, c.len, c.src == FROM_ESPNOW).valid) return false;
  return xQueueSend(commandQueue, &c, 0) == pdTRUE;
}

// Only loop() owns active. A queued command can never overwrite the origin
// of the read currently awaiting its UART reply.
void startGuard(unsigned long durationMs) {
  guardStartedAt = millis();
  guardDurationMs = durationMs;
}

void processIncoming() {
  if (waitingForReply) return;
  if (guardDurationMs != 0) {
    if (millis() - guardStartedAt < guardDurationMs) return;
    guardDurationMs = 0; // Do not retain a deadline across days of idle time
  }
  BridgeCommand c;
  while (xQueueReceive(commandQueue, &c, 0) == pdTRUE) {
    if (c.src == FROM_ESPNOW) {
      lastEspNowReceiveMs = c.receivedAt;
      lastRadioUseMs = millis();
    }
    if (millis() - c.receivedAt > QUEUE_MAX_AGE_MS) {
      Serial.println("Bridge: expired queued command discarded");
      printCommand("Expired command", c);
      continue;
    }
    startCommand(c);
    return;
  }
}

// UDP datagrams use the same bounded command queue as ESP-NOW.
void handleUdp() {
  if (WiFi.status() != WL_CONNECTED) {
    if (udpStarted) {
      udp.stop();
      udpStarted = false;
    }
    return;
  }

  if (!udpStarted) {
    udpStarted = udp.begin(UDP_PORT);
    if (udpStarted) {
      Serial.print("UDP listening on ");
      Serial.print(WiFi.localIP());
      Serial.printf(":%u\n", UDP_PORT);
    }
    return;
  }

  int packetSize = udp.parsePacket();
  if (packetSize <= 0) {
    return;
  }

  BridgeCommand c;
  c.src = FROM_UDP;
  const IPAddress remote = udp.remoteIP();
  for (size_t i = 0; i < 4; ++i) c.ip[i] = remote[i];
  c.port = udp.remotePort();
  c.receivedAt = millis();
  if (packetSize > static_cast<int>(sizeof(c.data))) {
    while (udp.available()) udp.read();
    Serial.println("UDP: oversized command rejected (not truncated)");
    return;
  }
  c.len = udp.read(c.data, sizeof(c.data));
  if (c.len != packetSize || !enqueueCommand(c)) {
    Serial.println("UDP: invalid command or command queue full");
  }
}

// ============================================================
// Reply path:  UART -> network (same protocol the command came from)
// ============================================================
void pollFpga() {
  while (FPGA_UART.available()) {
    uint8_t b = FPGA_UART.read();

    if (!waitingForReply) {
      // Late bytes must not become the next client's reply. Wait for silence
      // longer than the RTL timeout before accepting another transaction.
      if (guardDurationMs != RECOVERY_IDLE_MS) { // Only the first byte of a burst
        debugPrint("From FPGA: unexpected byte %02X, no read was waiting", b);
      }
      startGuard(RECOVERY_IDLE_MS);
      continue;
    }
    if (millis() - cmdSentMs >= REPLY_TIMEOUT_MS) {
      abortCommand("UART response deadline expired");
      continue;
    }
    if (rxLen == 0 && b != 0x87) {
      debugPrint("From FPGA: first byte is %02X instead of 87", b);
      abortCommand("Invalid FPGA reply header");
      continue;
    }
    rxBuf[rxLen++] = b;
    if (static_cast<size_t>(rxLen) == expectedReplySize) {
      finishReply();
      return;
    }
  }

  if (!waitingForReply) {
    return;
  }

  if (millis() - cmdSentMs >= REPLY_TIMEOUT_MS) {
    abortCommand("FPGA reply missing or incomplete");
  }
}

void abortCommand(const char *reason) {
  Serial.printf("Bridge: %s; discarding %d reply bytes\n", reason, rxLen);
  printCommand("Failed command", active);
  if (DEBUG_PRINTS && rxLen > 0) {
    char bytes[DEBUG_DATA_BYTES * 3 + 5];
    formatBytes(bytes, sizeof(bytes), rxBuf, rxLen);
    debugPrint("From FPGA, incomplete or invalid: %s", bytes);
  }
  waitingForReply = false;
  active.src = FROM_NONE;
  rxLen = 0;
  startGuard(RECOVERY_IDLE_MS);
}

void finishReply() {
  if (!BridgeRtl::validReply(rxBuf, rxLen, expectedReplySize)) {
    abortCommand("Invalid FPGA reply trailer/length");
    return;
  }
  const bool sent = sendReply(); // First, so the print never delays the reply
  printReadback(sent);
  waitingForReply = false;
  active.src = FROM_NONE;
  startGuard(TRANSACTION_GUARD_MS);
}

// For example: "Readback addr=0x0A len=8 data=00 10 70 20 00 00 00 00 -> ESP-NOW 34:CD:B0:00:00:01"
void printReadback(bool sent) {
  if (!DEBUG_PRINTS) return;
  const int count = rxLen - 2; // Without the 87 header and the 6D trailer
  char data[DEBUG_DATA_BYTES * 3 + 5];
  char origin[32];
  formatBytes(data, sizeof(data), rxBuf + 1, count);
  formatOrigin(origin, sizeof(origin), active);
  debugPrint("Readback addr=0x%02X len=%d data=%s-> %s%s", active.data[1], count, data, origin,
    sent ? "" : " (NOT SENT)");
}

// Returns whether the reply was handed to the network; that does not confirm delivery.
bool sendReply() {
  if (active.src == FROM_UDP) {
    const IPAddress destination(active.ip[0], active.ip[1], active.ip[2], active.ip[3]);
    if (!udpStarted || !udp.beginPacket(destination, active.port)) {
      Serial.println("UDP: cannot start reply datagram");
      return false;
    }
    const size_t written = udp.write(rxBuf, rxLen);
    const int sent = udp.endPacket();
    if (written != static_cast<size_t>(rxLen) || sent != 1) {
      Serial.println("UDP: reply send failed");
      return false;
    }
    return true;
  } else if (active.src == FROM_ESPNOW) {
    if (!esp_now_is_peer_exist(active.mac)) {
      esp_now_peer_info_t peer = {};
      memcpy(peer.peer_addr, active.mac, 6);
      peer.channel = 0;            // 0 = current channel
      peer.ifidx = WIFI_IF_STA;
      peer.encrypt = false;
      if (esp_now_add_peer(&peer) != ESP_OK) {
        Serial.println("ESP-NOW: failed to add reply peer");
        return false;
      }
    }
    esp_err_t r = esp_now_send(active.mac, rxBuf, rxLen);
    lastRadioUseMs = millis();
    if (r != ESP_OK) Serial.printf("ESP-NOW: reply send failed (%d)\n", r);
    return r == ESP_OK;
  }
  return false;
}

// ============================================================
// ESP-NOW callback copies validated command + source into a thread-safe FIFO.
// ============================================================
void onReceive(const esp_now_recv_info_t *info, const uint8_t *incomingData, int len) {
  if (info == nullptr || incomingData == nullptr || len < 3 ||
      len > static_cast<int>(BridgeRtl::ESPNOW_LIMIT)) {
    debugPrint("ESP-NOW: packet of %d bytes ignored", len);
    return;
  }
  BridgeCommand c;
  c.src = FROM_ESPNOW;
  c.len = len;
  c.receivedAt = millis();
  memcpy(c.data, incomingData, len);
  memcpy(c.mac, info->src_addr, 6);
  // Drop on overflow/invalid framing; never block the WiFi task or fabricate a reply.
  if (!enqueueCommand(c)) printCommand("ESP-NOW command dropped, invalid or queue full", c);
}

// ============================================================
// Setup
// ============================================================
void setup() {
  Serial.setTxBufferSize(SERIAL_TX_BUFFER_BYTES); // Prints wait here instead of holding up the bridge
  Serial.begin(115200);
  delay(300);
  Serial.println("FIRMWARE: RTL command bridge (source-routed replies), built " __DATE__ " " __TIME__);
  FPGA_UART.setRxBufferSize(512); // Full 256-byte read plus framing
  FPGA_UART.begin(FPGA_BAUD, SERIAL_8N1, FPGA_RX_PIN, FPGA_TX_PIN);
  if (!FPGA_UART) {
    Serial.println("Cannot initialize FPGA UART");
    while (true) delay(1000);
  }
  commandQueue = xQueueCreate(8, sizeof(BridgeCommand));
  if (commandQueue == nullptr) {
    Serial.println("Cannot allocate bridge command queue");
    while (true) delay(1000);
  }

  setupWiFi();

  Serial.print("Receiver MAC address: ");
  Serial.println(WiFi.macAddress());
  uint8_t mac[6] = {0};
  WiFi.macAddress(mac);
  snprintf(otaHostname, sizeof(otaHostname), "%s-%02X%02X%02X", OTA_HOSTNAME_PREFIX, mac[3], mac[4], mac[5]);
  Serial.printf("OTA hostname: %s\n", otaHostname);

  // ESP-NOW
  if (esp_now_init() != ESP_OK) {
    while (true) delay(1000);
  }
  if (esp_now_register_recv_cb(onReceive) != ESP_OK) {
    Serial.println("Cannot register ESP-NOW command receiver");
    while (true) delay(1000);
  }
  espNowReady = true;
}

// ============================================================
// Main loop
// ============================================================
void loop() {
  serviceWiFi();

  pollFpga();         // collect / forward the FPGA answer
  handleUdp();        // queue UDP alongside ESP-NOW, preserving each origin
  processIncoming();  // at most one UART transaction at a time

  if (otaEnabled && WiFi.status() == WL_CONNECTED) {
    ArduinoOTA.handle();
  }
}
