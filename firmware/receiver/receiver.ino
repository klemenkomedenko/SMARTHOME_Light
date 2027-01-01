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
#include <type_traits>

#include "secrets.h"
#include "bridge_protocol.h"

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
const bool LOG_READBACKS = true;  // One line for every state read from the FPGA
const int LOG_READBACK_BYTES = 16; // Longer reads are cut in the log only
const bool LOG_RAW_FRAMES = false; // Avoid blocking UART service on slow debug output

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
void printHex(const char *label, const uint8_t *data, int len);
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
        Serial.printf("WiFi OK, RSSI: %d dBm\n", WiFi.RSSI());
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
    Serial.printf("ESP-NOW listening on channel %u; no packets received yet.\n", activeEspNowChannel);
  } else {
    Serial.printf("ESP-NOW listening on channel %u; last packet %lu ms ago.\n", activeEspNowChannel, millis() - lastEspNowReceiveMs);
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
void printHex(const char *label, const uint8_t *data, int len) {
  if (!LOG_RAW_FRAMES) return;
  Serial.print(label);
  for (int i = 0; i < len; i++) {
    if (data[i] < 0x10) {
      Serial.print('0');
    }
    Serial.print(data[i], HEX);
    Serial.print(i == len - 1 ? '\n' : ' ');
  }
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
  printHex(c.src == FROM_UDP ? "UDP RX: " : "ESP-NOW RX: ", c.data, c.len);
  const size_t written = FPGA_UART.write(c.data, c.len);
  FPGA_UART.flush(true); // TX only: never discard an immediately arriving read reply
  if (written != static_cast<size_t>(c.len)) {
    abortCommand("UART short write");
    return;
  }
  cmdSentMs = millis();
  waitingForReply = expectedReplySize != 0;
  if (!waitingForReply) {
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
      startGuard(RECOVERY_IDLE_MS);
      continue;
    }
    if (millis() - cmdSentMs >= REPLY_TIMEOUT_MS) {
      abortCommand("UART response deadline expired");
      continue;
    }
    if (rxLen == 0 && b != 0x87) {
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
  printHex("FPGA reply: ", rxBuf, rxLen);
  const bool sent = sendReply(); // First, so the print never delays the reply
  printReadback(sent);
  waitingForReply = false;
  active.src = FROM_NONE;
  startGuard(TRANSACTION_GUARD_MS);
}

// For example: "Readback addr=0x0A len=8 data=00 10 70 20 00 00 00 00 -> ESP-NOW 34:CD:B0:00:00:01"
void printReadback(bool sent) {
  if (!LOG_READBACKS) return;
  const int count = rxLen - 2; // Without the 87 header and the 6D trailer
  char line[160];
  int used = snprintf(line, sizeof(line), "Readback addr=0x%02X len=%d data=", active.data[1], count);
  for (int i = 0; i < count && i < LOG_READBACK_BYTES; i++) {
    used += snprintf(line + used, sizeof(line) - used, "%02X ", rxBuf[i + 1]);
  }
  if (count > LOG_READBACK_BYTES) used += snprintf(line + used, sizeof(line) - used, "... ");
  if (active.src == FROM_UDP) {
    used += snprintf(line + used, sizeof(line) - used, "-> UDP %u.%u.%u.%u:%u",
      active.ip[0], active.ip[1], active.ip[2], active.ip[3], active.port);
  } else {
    used += snprintf(line + used, sizeof(line) - used, "-> ESP-NOW %02X:%02X:%02X:%02X:%02X:%02X",
      active.mac[0], active.mac[1], active.mac[2], active.mac[3], active.mac[4], active.mac[5]);
  }
  Serial.printf("%s%s\n", line, sent ? "" : " (NOT SENT)");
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
    return;
  }
  BridgeCommand c;
  c.src = FROM_ESPNOW;
  c.len = len;
  c.receivedAt = millis();
  memcpy(c.data, incomingData, len);
  memcpy(c.mac, info->src_addr, 6);
  // Drop on overflow/invalid framing; never block the WiFi task or fabricate a reply.
  enqueueCommand(c);
}

// ============================================================
// Setup
// ============================================================
void setup() {
  Serial.setTxBufferSize(1024); // Prints wait here instead of holding up the bridge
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
