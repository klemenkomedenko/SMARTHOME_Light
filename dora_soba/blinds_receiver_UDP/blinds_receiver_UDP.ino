// ============================================================
// blinds_bridge_v2 - RECEIVER ESP32 command bridge
//   PC (UDP) / other ESP32 (ESP-NOW)  ->  UART  ->  FPGA
//   FPGA reply (UART)  ->  sent back over the SAME protocol the command came from
// ============================================================

#include <WiFi.h>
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
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 15000;
const unsigned long WIFI_CHECK_INTERVAL_MS = 30000;
const char OTA_HOSTNAME[] = "blinds-receiver";

// UDP port the PC script sends to (must match --port / DEST_PORT in lights.py)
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
bool wifiWasConnected = false;
bool udpStarted = false;
unsigned long lastWiFiCheckMs = 0;
unsigned long lastEspNowReceiveMs = 0;

WiFiUDP udp;

// ============================================================
// Forward declarations
// ============================================================
bool connectWiFiForOTA();
void startWiFiConnection();
void checkWiFiForOTA();
bool setEspNowFallbackChannel();
void syncEspNowChannelWithWiFi();
void printEspNowStatus();
void setupOTA();
void printHex(const char *label, const uint8_t *data, int len);
void startCommand(const BridgeCommand &c);
void processIncoming();
void handleUdp();
void pollFpga();
void finishReply();
void sendReply();
void abortCommand(const char *reason);
bool enqueueCommand(const BridgeCommand &c);
void startGuard(unsigned long durationMs);
void onReceive(const esp_now_recv_info_t *info, const uint8_t *data, int len);

// ============================================================
// WiFi / OTA update support
// ============================================================
bool connectWiFiForOTA() {
  startWiFiConnection();

  Serial.print("Connecting to WiFi for OTA");
  // Try briefly during startup so ESP-NOW can still start if WiFi is down.
  // checkWiFiForOTA() continues retrying forever from loop().
  unsigned long startedAt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startedAt < WIFI_CONNECT_TIMEOUT_MS) {
    delay(250);
    Serial.print('.');
  }
  Serial.println();

  if (WiFi.status() != WL_CONNECTED) {
    wifiWasConnected = false;
    lastWiFiCheckMs = millis();
    Serial.printf("WiFi connection failed with status %d; OTA disabled, ESP-NOW still active.\n", WiFi.status());
    WiFi.disconnect(false);
    return false;
  }

  wifiWasConnected = true;
  lastWiFiCheckMs = millis();
  Serial.print("OTA ready on IP: ");
  Serial.println(WiFi.localIP());
  return true;
}

void startWiFiConnection() {
  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.disconnect(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void checkWiFiForOTA() {
  unsigned long now = millis();
  if (now - lastWiFiCheckMs < WIFI_CHECK_INTERVAL_MS) {
    return;
  }
  lastWiFiCheckMs = now;

  if (WiFi.status() == WL_CONNECTED) {
    syncEspNowChannelWithWiFi();
    if (!wifiWasConnected) {
      wifiWasConnected = true;
      Serial.print("WiFi connected again, OTA IP: ");
      Serial.println(WiFi.localIP());
      if (!otaEnabled) {
        setupOTA();
      }
    } else {
      Serial.printf("WiFi OK, RSSI: %d dBm\n", WiFi.RSSI());
    }
    printEspNowStatus();
    return;
  }

  wl_status_t wifiStatus = WiFi.status();
  if (wifiWasConnected) {
    Serial.printf("WiFi connection lost with status %d. Reconnecting for OTA...\n", wifiStatus);
  } else {
    Serial.printf("WiFi still not connected, status %d. Retrying for OTA...\n", wifiStatus);
  }

  wifiWasConnected = false;
  setEspNowFallbackChannel();
  printEspNowStatus();
  Serial.println("WiFi retry started; retries continue forever while disconnected.");
  startWiFiConnection();
}

bool setEspNowFallbackChannel() {
  esp_err_t channelResult = esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (channelResult != ESP_OK) {
    Serial.println("Failed to set ESP-NOW fallback channel!");
    return false;
  }

  activeEspNowChannel = ESPNOW_CHANNEL;
  return true;
}

void syncEspNowChannelWithWiFi() {
  if (!espNowReady || WiFi.status() != WL_CONNECTED) {
    return;
  }

  uint8_t wifiChannel = WiFi.channel();
  if (wifiChannel == 0 || wifiChannel == activeEspNowChannel) {
    return;
  }

  Serial.printf("WiFi channel changed from %u to %u. ESP-NOW receiver is now listening on WiFi channel.\n", activeEspNowChannel, wifiChannel);
  activeEspNowChannel = wifiChannel;

  if (activeEspNowChannel != ESPNOW_CHANNEL) {
    Serial.printf("WARNING: WiFi is on channel %u, not configured channel %u. ESP-NOW sender must use the same channel.\n",
      activeEspNowChannel,
      ESPNOW_CHANNEL);
  }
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
  ArduinoOTA.setHostname(OTA_HOSTNAME);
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
    if (c.src == FROM_ESPNOW) lastEspNowReceiveMs = c.receivedAt;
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
  sendReply();
  waitingForReply = false;
  active.src = FROM_NONE;
  startGuard(TRANSACTION_GUARD_MS);
}

void sendReply() {
  if (active.src == FROM_UDP) {
    const IPAddress destination(active.ip[0], active.ip[1], active.ip[2], active.ip[3]);
    if (!udpStarted || !udp.beginPacket(destination, active.port)) {
      Serial.println("UDP: cannot start reply datagram");
      return;
    }
    const size_t written = udp.write(rxBuf, rxLen);
    const int sent = udp.endPacket();
    if (written != static_cast<size_t>(rxLen) || sent != 1) {
      Serial.println("UDP: reply send failed");
      return;
    }
    Serial.print("Reply sent via UDP to ");
    Serial.print(destination);
    Serial.printf(":%u\n", active.port);
  } else if (active.src == FROM_ESPNOW) {
    if (!esp_now_is_peer_exist(active.mac)) {
      esp_now_peer_info_t peer = {};
      memcpy(peer.peer_addr, active.mac, 6);
      peer.channel = 0;            // 0 = current channel
      peer.ifidx = WIFI_IF_STA;
      peer.encrypt = false;
      if (esp_now_add_peer(&peer) != ESP_OK) {
        Serial.println("ESP-NOW: failed to add reply peer");
        return;
      }
    }
    esp_err_t r = esp_now_send(active.mac, rxBuf, rxLen);
    Serial.printf("ESP-NOW reply queued (result %d; not a delivery confirmation)\n", r);
  }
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

  otaEnabled = connectWiFiForOTA();
  if (otaEnabled) {
    setupOTA();
  }

  Serial.print("Receiver MAC address: ");
  Serial.println(WiFi.macAddress());

  if (WiFi.status() == WL_CONNECTED) {
    activeEspNowChannel = WiFi.channel();
  } else {
    if (!setEspNowFallbackChannel()) {
      while (true) delay(1000);
    }
  }

  Serial.printf("ESP-NOW receive channel: %u\n", activeEspNowChannel);
  if (activeEspNowChannel != ESPNOW_CHANNEL) {
    Serial.printf("WARNING: WiFi is on channel %u, not configured channel %u. ESP-NOW sender must use the same channel.\n",
      activeEspNowChannel,
      ESPNOW_CHANNEL);
  }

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
  checkWiFiForOTA();

  pollFpga();         // collect / forward the FPGA answer
  handleUdp();        // queue UDP alongside ESP-NOW, preserving each origin
  processIncoming();  // at most one UART transaction at a time

  if (otaEnabled && WiFi.status() == WL_CONNECTED) {
    ArduinoOTA.handle();
  }
}
