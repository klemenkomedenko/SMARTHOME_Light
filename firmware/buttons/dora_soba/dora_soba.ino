// ============================================================
// COMBINED SENDER ESP32
// Light buttons -> ESP-NOW -> light receiver ESP32
// Blind buttons -> ESP-NOW -> blind receiver ESP32
//
// Both receivers must use the same ESP-NOW channel as this sender.
//
// Pin assignment (board input -> GPIO):
//   I1  GPIO5   -
//   I2  GPIO6   -
//   I3  GPIO4   Blind 1 up
//   I4  GPIO7   Blind 1 down
//   I5  GPIO8   Light 2 button
//   I6  GPIO0   Light 1 button
//   I7  GPIO1   -
//   I8  GPIO2   -
//   I9  GPIO3   -
//   I10 GPIO19  -
//   I11 GPIO18  -
//   I12 GPIO10  -
// ============================================================

#include <WiFi.h>
#include <Preferences.h>
#include <ArduinoOTA.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "secrets.h"
#include "light_protocol.h"

// ============================================================
// Debug prints
// true:  also every button press, every command sent and every state change.
// false: only startup messages, connection changes, warnings and errors.
// ============================================================
const bool DEBUG_PRINTS = true;
const size_t DEBUG_LINE_BYTES = 200;
const size_t SERIAL_TX_BUFFER_BYTES = 4096; // Holds the burst of lines at startup

// ============================================================
// Receiver ESP32 MAC addresses
// ============================================================
const uint8_t LIGHT_1_RECEIVER_MAC[] = {0x34, 0xCD, 0xB0, 0x91, 0x32, 0xAC};
const uint8_t LIGHT_2_RECEIVER_MAC[] = {0x34, 0xCD, 0xB0, 0x91, 0x32, 0xAC};
const uint8_t BLIND_RECEIVER_MAC[] = {0x34, 0xCD, 0xB0, 0x84, 0xA6, 0xD8};

// ============================================================
// Tuning
// ============================================================
const unsigned long DEBOUNCE_MS = 25;
const unsigned long BLIND_RELEASE_DEBOUNCE_MS = 5;
const unsigned long LIGHT_TAP_MAX_MS = 500;
const unsigned long BLIND_TAP_MAX_MS = 400;
// Each blind has its own travel time in myBlinds. The FPGA counts it in 16 bits
// of 2 ms steps, so 131 s is the longest time it can hold.
const uint8_t BLIND_TRAVEL_MAX_S = 131;
// Stop has no reply and is safe to repeat, so a lost packet is covered.
const uint8_t BLIND_STOP_REPEATS = 3; // Extra sends after the first
const unsigned long BLIND_STOP_REPEAT_MS = 100;
// A move is repeated too: the FPGA ignores it while the blind already moves that way.
// The repeats last longer than one WiFi scan of the receiver (120 ms).
const uint8_t BLIND_MOVE_REPEATS = 3; // Extra sends after the first
const unsigned long BLIND_MOVE_REPEAT_MS = 100;
// How often each blind's setup is sent again. The FPGA ignores buttons without it.
const unsigned long BLIND_SETUP_RESEND_MS = 5000;
// The FPGA ends a movement itself. The sender's own stop comes this much later, because
// the FPGA may first wait for the motor pause.
const unsigned long BLIND_TRAVEL_MARGIN_MS = 3000;
// While a blind moves, the sender asks the FPGA whether it still does. Without answers
// it stops asking for a while, because an unanswered read holds up the receiver.
const unsigned long BLIND_READ_MS = 500;
const unsigned long BLIND_READ_TIMEOUT_MS = 250;
const uint8_t BLIND_READ_MAX_MISSED = 3;
const unsigned long BLIND_READ_PAUSE_MS = 60000;
// The FPGA changes duty by g_DIM_STEP (41) per command, so the full range takes
// 100 commands: 10 seconds.
// Preserve the existing pacing instead of flooding the radio with a burst.
const unsigned long DIM_STEP_MS = 100;
const unsigned long LIGHT_POLL_MS = 500;
const unsigned long LIGHT_REPLY_TIMEOUT_MS = 250;
const unsigned long LIGHT_STATE_MAX_AGE_MS = 2000;
const unsigned long LIGHT_WRITE_GUARD_MS = 10;
const unsigned long LIGHT_RECOVERY_MS = 150; // Longer than RTL's 100 ms parser timeout
const uint16_t DEFAULT_BRIGHTNESS = 2048; // Half of the 4096-step PWM period
static_assert(DEFAULT_BRIGHTNESS <= LightRtl::MAX_DUTY, "Initial duty exceeds 12 bits");
const uint8_t ESPNOW_CHANNEL = 1;
const char* OTA_HOSTNAME = "dora_soba";
// WiFi is only needed for OTA. It is searched for in the background, one
// channel at a time, so the radio is never away from the ESP-NOW channel for long.
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 10000;
const unsigned long WIFI_RETRY_MS = 30000;            // Pause after a failed connection
const unsigned long WIFI_SCAN_CHANNEL_MS = 120;       // Time away from ESP-NOW per scan
const unsigned long WIFI_FIRST_SCAN_INTERVAL_MS = 100; // First pass over all channels
const unsigned long WIFI_SCAN_INTERVAL_MS = 5000;     // Every later scan
const unsigned long WIFI_MAX_DEFER_MS = 60000;        // Scan at the latest after this long
const unsigned long WIFI_STATUS_INTERVAL_MS = 30000;
const uint8_t WIFI_CHANNEL_COUNT = 13;

uint8_t activeEspNowChannel = ESPNOW_CHANNEL;
bool otaReady = false;
bool startupPacketsSent = false;

enum class WiFiLink : uint8_t { SEARCHING, SCANNING, CONNECTING, CONNECTED };
WiFiLink wifiLink = WiFiLink::SEARCHING;
uint8_t lastWiFiChannel = ESPNOW_CHANNEL; // Where the router was last seen
uint8_t wifiFirstScans = 0;               // Channels done in the first pass
uint8_t wifiSweepChannel = 0;
bool wifiScanKnownNext = true;
unsigned long wifiStepAt = 0;             // Last scan, connection start or status check
unsigned long wifiWaitMs = 0;
unsigned long lastChannelCheckMs = 0;

// ============================================================
// Packet format
// ============================================================
const uint8_t PACKET_HEADER = 0x4B;
const uint8_t PACKET_EOP = 0x0D;
const size_t MAX_PACKET_BYTES = 250;

using LightPacket = LightRtl::Packet;

// ============================================================
// Light buttons: tap toggles on/off, hold dims up/down
// ============================================================
const int LIGHT_DESTINATION_SLOTS = 2;

struct LightDestination {
  const uint8_t* receiverMac;
  const char* receiverName;
  const uint8_t on_off_addr;
  const uint8_t inc_addr;
  const uint8_t dec_addr;

  // Configuration only, not cached live duty. Destinations sharing a receiver
  // must use the same global initial duty.
  const uint16_t initialDuty;
  uint64_t mask;
  uint64_t incrementBits;
  uint64_t decrementBits;
  uint64_t enableBits;
  uint64_t disableBits;
};

struct LightButton {
  const int pin;
  LightDestination destinations[LIGHT_DESTINATION_SLOTS];

  int buttonState;
  int lastButtonState;
  unsigned long lastDebounceTime;

  bool isPressed;
  bool wasOnAtPress;
  bool isDimming;
  bool dimmingUp;
  bool lightOn;

  unsigned long pressStartTime;
  unsigned long dimTimer;
  bool stateKnown = false;
  bool ignorePress = false;
};

LightButton lightButtons[] = {
  {
    0,
    {
      {LIGHT_1_RECEIVER_MAC, "light 1 receiver", LightRtl::ENABLE_MASK, LightRtl::INCREMENT_MASK, LightRtl::DECREMENT_MASK, DEFAULT_BRIGHTNESS, 0x0000000020701000ULL, 0x0000000020701000ULL, 0x0000000020701000ULL, 0x0000000020701000ULL, 0x0000000000000000ULL},
      {nullptr, nullptr, 0x00, 0x00, 0x00, 0, 0, 0, 0, 0, 0},
    },
    HIGH, HIGH, 0, false, false, false, false, false, 0, 0
  },
  {
    8,
    {
      {LIGHT_2_RECEIVER_MAC, "light 2 receiver", LightRtl::ENABLE_MASK, LightRtl::INCREMENT_MASK, LightRtl::DECREMENT_MASK, DEFAULT_BRIGHTNESS, 0x0000002208000000ULL, 0x0000002208000000ULL, 0x0000002208000000ULL, 0x0000002208000000ULL, 0x0000000000000000ULL},
      {nullptr, nullptr, 0x00, 0x00, 0x00, 0, 0, 0, 0, 0, 0},
    },
    HIGH, HIGH, 0, false, false, false, false, false, 0, 0
  },
};

const int NUM_LIGHT_BUTTONS = sizeof(lightButtons) / sizeof(lightButtons[0]);

// Only loop() changes these states. The WiFi callback copies replies into a
// FreeRTOS queue, never directly modifies buttons or transmits from the callback.
struct LightPeerState {
  const uint8_t *mac;
  uint64_t enabled;
  bool known;
  unsigned long confirmedAt;
  unsigned long requestedAt;
};
LightPeerState lightPeers[NUM_LIGHT_BUTTONS * LIGHT_DESTINATION_SLOTS] = {};
int lightPeerCount = 0;
int pendingLightRead = -1;
int urgentLightRead = -1;
int nextLightPoll = 0;
unsigned long lightReadStartedAt = 0;
unsigned long lightTransportReadyAt = 0;

struct LightReplyEvent {
  uint8_t mac[6];
  uint8_t bytes[LightRtl::ENABLE_REPLY_SIZE];
};
QueueHandle_t lightReplyQueue = nullptr;

struct LightWriteRequest {
  LightButton *button;
  LightDestination *destination;
  LightPacket packet;
  unsigned long queuedAt;
};
constexpr size_t LIGHT_WRITE_QUEUE_SIZE = 8;
LightWriteRequest lightWrites[LIGHT_WRITE_QUEUE_SIZE] = {};
size_t lightWriteHead = 0;
size_t lightWriteCount = 0;

// ============================================================
// Blind buttons
// ============================================================
struct BlindButton {
  const int pin;
  const bool goingUp;

  int buttonState;
  int lastButtonState;
  unsigned long lastDebounceTime;

  bool isPressed;
  unsigned long pressStartTime;
  bool holdActive;
  bool wasStopPress;
};

enum BlindMotion { STOPPED, GOING_UP, GOING_DOWN };

struct Blind {
  BlindButton btnUp;
  BlindButton btnDown;
  BlindMotion motion;
  uint8_t addrBase;
  uint8_t addrUp;
  uint8_t addrDown;
  const char* name;
  const uint8_t* receiverMac;
  const char* receiverName;
  // Seconds for a full movement plus a margin. The travel limit in the FPGA. Also
  // ends the movement here when the FPGA does not report the end.
  uint8_t travelSeconds;

  unsigned long moveStartedAt = 0;
  unsigned long lastStopSentAt = 0;
  uint8_t stopRepeatsLeft = 0;
  unsigned long lastMoveSentAt = 0;
  uint8_t moveRepeatsLeft = 0;
  unsigned long lastReadAt = 0;
  uint8_t readsMissed = 0;
};

// Reply to a read of the up and down registers: 87 up down 6D.
constexpr size_t BLIND_REPLY_SIZE = 4;
struct BlindReplyEvent {
  uint8_t mac[6];
  uint8_t bytes[BLIND_REPLY_SIZE];
};
QueueHandle_t blindReplyQueue = nullptr;
Blind *pendingBlindRead = nullptr; // One read at a time, because replies carry no address
bool blindReadOutdated = false;    // A button changed the movement after the read was sent
unsigned long blindReadStartedAt = 0;

Blind myBlinds[] = {
  {
    {4, true, HIGH, HIGH, 0, false, 0, false, false},
    {7, false, HIGH, HIGH, 0, false, 0, false, false},
    STOPPED, 0x00, 0x00 + 0x03, 0x00 + 0x04, "Blind 1", BLIND_RECEIVER_MAC, "blind receiver", 60
  },
};

const int NUM_BLINDS = sizeof(myBlinds) / sizeof(myBlinds[0]);

// ============================================================
// Forward declarations
// ============================================================
void debugPrint(const char *format, ...) __attribute__((format(printf, 1, 2)));
void printSend(const char *label, const char *receiverName, const uint8_t receiverMac[], const uint8_t bytes[], size_t size, esp_err_t result);
void addEspNowPeer(const uint8_t receiverMac[], const char* receiverName);
void setupWiFi();
void serviceWiFi();
bool radioBusy();
uint8_t nextWiFiScanChannel();
void searchWiFiAgain(unsigned long waitMs);
void useEspNowFallbackChannel();
void handleWiFiConnected();
void rememberWiFiChannel(uint8_t channel);
bool anyButtonDown();
void sendStartupPackets();
void setupOta();
void warnIfPinConflict(int firstPin, const char* firstName, int secondPin, const char* secondName);

int getLightButtonState(LightButton &button);
void handleLightButton(LightButton &button);
void sendLightDim(LightButton &button);
void sendLightOn(LightButton &button);
void sendLightOff(LightButton &button);
void sendLightBrightness(LightButton &button);
void sendLightPacket(LightButton &button, LightDestination &destination, const LightPacket &packet);
void printLightResult(LightButton &button, LightDestination &destination, const LightPacket &packet, esp_err_t result);
int findLightPeer(const uint8_t *mac);
void setupLightReadback();
void updateConfirmedLightStates();
void serviceLightTransport();
void startLightRead(int peerIndex);
void onReceive(const esp_now_recv_info_t *info, const uint8_t *data, int length);

int getBlindButtonState(BlindButton &button);
void handleBlindButton(Blind &blind, BlindButton &button);
void sendBlindCommandPacket(Blind &blind, uint8_t addr, uint8_t data);
void sendBlindRawPacket(Blind &blind, uint8_t addr, uint8_t length, const uint8_t data[]);
void sendBlindInitPacket(Blind &blind);
void sendBlindEnablePacket(Blind &blind);
void resendBlindSetup();
uint8_t blindTravelSeconds(const Blind &blind);
void sendBlindBothStop(Blind &blind, BlindButton &triggeringButton);
void sendBlindStopPackets(Blind &blind);
void stopBlind(Blind &blind);
void serviceBlind(Blind &blind);
void startBlindRead(Blind &blind);
void serviceBlindReadback();

void onSendCallback(const wifi_tx_info_t *info, esp_now_send_status_t status);

// ============================================================
// Setup
// ============================================================
void setup() {
  Serial.setTxBufferSize(SERIAL_TX_BUFFER_BYTES);
  Serial.begin(115200);
  delay(300);

  for (int i = 0; i < NUM_LIGHT_BUTTONS; i++) {
    pinMode(lightButtons[i].pin, INPUT_PULLUP);
  }

  for (int i = 0; i < NUM_BLINDS; i++) {
    pinMode(myBlinds[i].btnUp.pin, INPUT_PULLUP);
    pinMode(myBlinds[i].btnDown.pin, INPUT_PULLUP);
  }

  for (int lightIndex = 0; lightIndex < NUM_LIGHT_BUTTONS; lightIndex++) {
    for (int blindIndex = 0; blindIndex < NUM_BLINDS; blindIndex++) {
      warnIfPinConflict(lightButtons[lightIndex].pin, "light", myBlinds[blindIndex].btnUp.pin, "blind up");
      warnIfPinConflict(lightButtons[lightIndex].pin, "light", myBlinds[blindIndex].btnDown.pin, "blind down");
    }
  }

  setupWiFi();

  Serial.print("Sender MAC address: ");
  Serial.println(WiFi.macAddress());

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed!");
    while (true) delay(1000);
  }

  esp_now_register_send_cb(onSendCallback);
  setupLightReadback();

  for (int i = 0; i < NUM_LIGHT_BUTTONS; i++) {
    for (int destinationIndex = 0; destinationIndex < LIGHT_DESTINATION_SLOTS; destinationIndex++) {
      addEspNowPeer(lightButtons[i].destinations[destinationIndex].receiverMac, lightButtons[i].destinations[destinationIndex].receiverName);
    }
  }

  for (int i = 0; i < NUM_BLINDS; i++) {
    addEspNowPeer(myBlinds[i].receiverMac, myBlinds[i].receiverName);
  }

  Serial.println("--- Combined Sender Ready ---");

  for (int i = 0; i < NUM_LIGHT_BUTTONS; i++) {
    Serial.printf("Light button pin=%d sends to", lightButtons[i].pin);
    bool printedDestination = false;
    for (int destinationIndex = 0; destinationIndex < LIGHT_DESTINATION_SLOTS; destinationIndex++) {
      LightDestination &destination = lightButtons[i].destinations[destinationIndex];
      if (destination.receiverMac != nullptr) {
        Serial.printf(printedDestination ? " and %s" : " %s", destination.receiverName);
        printedDestination = true;
      }
    }
    Serial.println();
  }

  for (int i = 0; i < NUM_BLINDS; i++) {
    Serial.printf("%s up pin=%d down pin=%d sends to %s\n", myBlinds[i].name, myBlinds[i].btnUp.pin, myBlinds[i].btnDown.pin, myBlinds[i].receiverName);
  }
}

// ============================================================
// Main loop
// ============================================================
void loop() {
  serviceWiFi();

  if (otaReady && wifiLink == WiFiLink::CONNECTED) {
    ArduinoOTA.handle();
  }

  // The radio is on another channel for a moment. A press ends the scan early and
  // is handled as soon as the radio is back.
  if (wifiLink == WiFiLink::SCANNING) {
    if (anyButtonDown()) esp_wifi_scan_stop();
    return;
  }

  // Wait for the first WiFi search, because the receivers follow the router's
  // channel. A button press does not wait.
  if (!startupPacketsSent && (wifiLink == WiFiLink::CONNECTED || anyButtonDown() ||
      (wifiLink == WiFiLink::SEARCHING && wifiFirstScans >= WIFI_CHANNEL_COUNT))) {
    sendStartupPackets();
  }

  serviceLightTransport();

  for (int i = 0; i < NUM_LIGHT_BUTTONS; i++) {
    handleLightButton(lightButtons[i]);
  }

  for (int i = 0; i < NUM_BLINDS; i++) {
    handleBlindButton(myBlinds[i], myBlinds[i].btnUp);
    handleBlindButton(myBlinds[i], myBlinds[i].btnDown);
    serviceBlind(myBlinds[i]);
  }
  serviceBlindReadback();
  if (startupPacketsSent) {
    resendBlindSetup();
  }
}

// ============================================================
// Debug prints
// ============================================================
// Prints one line and adds the line end. A line that does not fit in the serial
// buffer is skipped and counted, so debug prints never hold up the buttons or the radio.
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

// One line per command. A failed send is always printed. "queued" means accepted
// for radio transmission, not applied by the FPGA.
void printSend(const char *label, const char *receiverName, const uint8_t receiverMac[], const uint8_t bytes[], size_t size, esp_err_t result) {
  if (result != ESP_OK) {
    Serial.printf("[%s -> %s] Send failed: %s\n", label, receiverName, esp_err_to_name(result));
  }
  if (!DEBUG_PRINTS) return;
  char hex[sizeof(LightRtl::Packet::bytes) * 3 + 1] = "";
  for (size_t i = 0; i < size && i < sizeof(LightRtl::Packet::bytes); ++i) {
    snprintf(hex + i * 3, sizeof(hex) - i * 3, "%02X ", bytes[i]);
  }
  debugPrint("[%s -> %s %02X:%02X:%02X:%02X:%02X:%02X] %squeued=%s", label, receiverName,
    receiverMac[0], receiverMac[1], receiverMac[2], receiverMac[3], receiverMac[4], receiverMac[5],
    hex, result == ESP_OK ? "OK" : "FAIL");
}

void addEspNowPeer(const uint8_t receiverMac[], const char* receiverName) {
  if (receiverMac == nullptr) {
    return;
  }

  if (esp_now_is_peer_exist(receiverMac)) {
    return;
  }

  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, receiverMac, 6);
  peerInfo.channel = 0; // Whatever channel the radio is on
  peerInfo.encrypt = false;

  if (esp_now_add_peer(&peerInfo) != ESP_OK) {
    Serial.printf("Failed to add ESP-NOW peer for %s!\n", receiverName);
    while (true) delay(1000);
  }
}

bool anyButtonDown() {
  for (int i = 0; i < NUM_LIGHT_BUTTONS; i++) {
    if (digitalRead(lightButtons[i].pin) == LOW) return true;
  }
  for (int i = 0; i < NUM_BLINDS; i++) {
    if (digitalRead(myBlinds[i].btnUp.pin) == LOW || digitalRead(myBlinds[i].btnDown.pin) == LOW) return true;
  }
  return false;
}

// Postpones WiFi scans while a button, command or reply needs the radio.
bool radioBusy() {
  for (int i = 0; i < NUM_BLINDS; i++) {
    if (myBlinds[i].stopRepeatsLeft > 0 || myBlinds[i].moveRepeatsLeft > 0) return true;
  }
  return anyButtonDown() || pendingBlindRead != nullptr || pendingLightRead >= 0 || urgentLightRead >= 0 || lightWriteCount > 0;
}

void sendStartupPackets() {
  startupPacketsSent = true;
  debugPrint("Sending startup packets on channel %u, WiFi %s", activeEspNowChannel,
    wifiLink == WiFiLink::CONNECTED ? "connected" : "not connected");
  for (int i = 0; i < NUM_LIGHT_BUTTONS; i++) {
    sendLightBrightness(lightButtons[i]);
  }
  for (int i = 0; i < NUM_BLINDS; i++) {
    sendBlindInitPacket(myBlinds[i]);
  }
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
  if (!otaReady) setupOta();
}

void setupOta() {
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);

  ArduinoOTA.onStart([]() {
    Serial.println("OTA update started");
  });

  ArduinoOTA.onEnd([]() {
    Serial.println("OTA update finished");
  });

  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    if (total > 0) {
      Serial.printf("OTA progress: %u%%\r", (progress * 100) / total);
    }
  });

  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("OTA error[%u]\n", error);
  });

  ArduinoOTA.begin();
  otaReady = true;
  Serial.println("OTA ready");
}

void warnIfPinConflict(int firstPin, const char* firstName, int secondPin, const char* secondName) {
  if (firstPin == secondPin) {
    Serial.printf("WARNING: GPIO %d is used by both %s and %s controls.\n", firstPin, firstName, secondName);
  }
}

// ============================================================
// Light state machine
// ============================================================
int findLightPeer(const uint8_t *mac) {
  if (mac == nullptr) return -1;
  for (int i = 0; i < lightPeerCount; ++i) {
    if (memcmp(lightPeers[i].mac, mac, 6) == 0) return i;
  }
  return -1;
}

void setupLightReadback() {
  for (int i = 0; i < NUM_LIGHT_BUTTONS; ++i) {
    for (int d = 0; d < LIGHT_DESTINATION_SLOTS; ++d) {
      const uint8_t *mac = lightButtons[i].destinations[d].receiverMac;
      if (mac != nullptr && findLightPeer(mac) < 0) {
        lightPeers[lightPeerCount++] = {mac, 0, false, 0, millis() - LIGHT_POLL_MS};
      }
    }
  }
  lightReplyQueue = xQueueCreate(8, sizeof(LightReplyEvent));
  blindReplyQueue = xQueueCreate(4, sizeof(BlindReplyEvent));
  if (lightReplyQueue == nullptr || blindReplyQueue == nullptr || esp_now_register_recv_cb(onReceive) != ESP_OK) {
    Serial.println("Cannot initialize readback; stopping setup");
    while (true) delay(1000);
  }
}

// Light and blind replies differ in length.
void onReceive(const esp_now_recv_info_t *info, const uint8_t *data, int length) {
  if (info == nullptr || data == nullptr || lightReplyQueue == nullptr || blindReplyQueue == nullptr) return;
  if (length == static_cast<int>(BLIND_REPLY_SIZE)) {
    BlindReplyEvent event = {};
    memcpy(event.mac, info->src_addr, sizeof(event.mac));
    memcpy(event.bytes, data, sizeof(event.bytes));
    xQueueSend(blindReplyQueue, &event, 0);
    return;
  }
  if (length != static_cast<int>(LightRtl::ENABLE_REPLY_SIZE)) return;
  LightReplyEvent event = {};
  memcpy(event.mac, info->src_addr, sizeof(event.mac));
  memcpy(event.bytes, data, sizeof(event.bytes));
  // Full queue drops the reply; timeout leaves state unknown, never falsely OFF.
  xQueueSend(lightReplyQueue, &event, 0);
}

void updateConfirmedLightStates() {
  const unsigned long now = millis();
  for (int i = 0; i < NUM_LIGHT_BUTTONS; ++i) {
    LightButton &button = lightButtons[i];
    bool known = true;
    bool anyOn = false;
    bool hasDestination = false;
    for (int d = 0; d < LIGHT_DESTINATION_SLOTS; ++d) {
      const LightDestination &destination = button.destinations[d];
      if (destination.receiverMac == nullptr) continue;
      hasDestination = true;
      const int p = findLightPeer(destination.receiverMac);
      if (p < 0 || !lightPeers[p].known || now - lightPeers[p].confirmedAt >= LIGHT_STATE_MAX_AGE_MS) {
        known = false;
      } else {
        anyOn = anyOn || LightRtl::groupIsOn(lightPeers[p].enabled, destination.mask);
      }
    }
    known = known && hasDestination;
    if (known && (!button.stateKnown || button.lightOn != anyOn)) {
      debugPrint("[Light pin %d] FPGA confirmed %s", button.pin, anyOn ? "ON" : "OFF");
    } else if (!known && button.stateKnown) {
      debugPrint("[Light pin %d] state UNKNOWN; waiting for FPGA readback", button.pin);
    }
    if (known) button.lightOn = anyOn; // The only assignment to live on/off state
    button.stateKnown = known;
  }
}

void startLightRead(int peerIndex) {
  const LightPacket request = LightRtl::readEnables();
  lightPeers[peerIndex].requestedAt = millis();
  // No other light write/read is sent until the response or timeout.
  pendingLightRead = peerIndex;
  lightReadStartedAt = millis();
  if (esp_now_send(lightPeers[peerIndex].mac, request.bytes, request.size) != ESP_OK) {
    lightPeers[peerIndex].known = false;
    pendingLightRead = -1;
    lightTransportReadyAt = millis() + LIGHT_RECOVERY_MS;
    Serial.println("[LIGHT] Read request could not be queued");
  }
}

void serviceLightTransport() {
  const unsigned long now = millis();
  LightReplyEvent event;
  while (xQueueReceive(lightReplyQueue, &event, 0) == pdTRUE) {
    // Reject unrelated, unsolicited, expired and malformed replies.
    if (pendingLightRead < 0 || now - lightReadStartedAt >= LIGHT_REPLY_TIMEOUT_MS ||
        memcmp(event.mac, lightPeers[pendingLightRead].mac, 6) != 0) {
      debugPrint("[LIGHT] Late or unexpected reply from %02X:%02X:%02X:%02X:%02X:%02X ignored",
        event.mac[0], event.mac[1], event.mac[2], event.mac[3], event.mac[4], event.mac[5]);
      continue;
    }
    const LightRtl::EnableReply reply = LightRtl::decodeEnables(event.bytes, sizeof(event.bytes));
    if (!reply.valid) {
      debugPrint("[LIGHT] Invalid reply ignored: starts with %02X, ends with %02X",
        event.bytes[0], event.bytes[sizeof(event.bytes) - 1]);
      continue;
    }
    LightPeerState &peer = lightPeers[pendingLightRead];
    if (!peer.known || peer.enabled != reply.enabled) { // Not every poll, only news
      debugPrint("[LIGHT] %02X:%02X:%02X:%02X:%02X:%02X reports enabled channels 0x%08lX%08lX",
        event.mac[0], event.mac[1], event.mac[2], event.mac[3], event.mac[4], event.mac[5],
        static_cast<unsigned long>(reply.enabled >> 32), static_cast<unsigned long>(reply.enabled & 0xFFFFFFFFUL));
    }
    peer.enabled = reply.enabled;
    peer.known = true;
    peer.confirmedAt = now;
    pendingLightRead = -1;
    lightTransportReadyAt = now + LIGHT_WRITE_GUARD_MS;
  }
  if (pendingLightRead >= 0 && now - lightReadStartedAt >= LIGHT_REPLY_TIMEOUT_MS) {
    Serial.println("[LIGHT] Readback timeout; receiver must return 87 + 8 enable bytes + 6D");
    lightPeers[pendingLightRead].known = false;
    pendingLightRead = -1;
    lightTransportReadyAt = now + LIGHT_RECOVERY_MS;
  }
  updateConfirmedLightStates();
  if (pendingLightRead >= 0 || static_cast<long>(now - lightTransportReadyAt) < 0) return;

  // Confirm enable writes before sending more light traffic.
  if (urgentLightRead >= 0) {
    const int peer = urgentLightRead;
    urgentLightRead = -1;
    startLightRead(peer);
    return;
  }
  if (lightWriteCount != 0) {
    const LightWriteRequest request = lightWrites[lightWriteHead];
    lightWriteHead = (lightWriteHead + 1) % LIGHT_WRITE_QUEUE_SIZE;
    --lightWriteCount;
    // Do not replay a long backlog of dim pulses after an outage.
    if (now - request.queuedAt > LIGHT_REPLY_TIMEOUT_MS * 2) {
      Serial.println("[LIGHT] Expired queued write discarded");
      return;
    }
    const esp_err_t result = esp_now_send(request.destination->receiverMac,
      request.packet.bytes, request.packet.size);
    printLightResult(*request.button, *request.destination, request.packet, result);
    lightTransportReadyAt = now + LIGHT_WRITE_GUARD_MS;
    if (request.packet.bytes[1] == LightRtl::ENABLE_MASK) {
      const int peer = findLightPeer(request.destination->receiverMac);
      if (peer >= 0) {
        lightPeers[peer].known = false;
        urgentLightRead = peer; // Even failed writes are reconciled, not assumed applied
        updateConfirmedLightStates();
      }
    }
    return;
  }
  for (int offset = 0; offset < lightPeerCount; ++offset) {
    const int peer = (nextLightPoll + offset) % lightPeerCount;
    if (now - lightPeers[peer].requestedAt >= LIGHT_POLL_MS) {
      nextLightPoll = (peer + 1) % lightPeerCount;
      startLightRead(peer);
      return;
    }
  }
}

void handleLightButton(LightButton &button) {
  int currentState = getLightButtonState(button);
  unsigned long now = millis();

  if (currentState == LOW && !button.isPressed) {
    button.isPressed = true;
    button.wasOnAtPress = button.lightOn;
    button.isDimming = false;
    button.pressStartTime = now;
    button.dimTimer = now;
    button.ignorePress = !button.stateKnown;
    debugPrint("[Light pin %d] Pressed, light is %s", button.pin,
      !button.stateKnown ? "UNKNOWN" : button.lightOn ? "ON" : "OFF");
    if (button.ignorePress) {
      Serial.printf("[Light pin %d] Waiting for confirmed state; press again after readback\n", button.pin);
      return;
    }

    if (!button.lightOn) {
      // FPGA loads initial duty while disabled; enabling writes a bitmap,
      // not a duty value. There is no live per-channel duty readback/cache.
      sendLightOn(button);
    }
  }

  if (currentState == LOW && button.isPressed && !button.ignorePress && button.stateKnown) {
    unsigned long heldMs = now - button.pressStartTime;

    if (heldMs > LIGHT_TAP_MAX_MS) {
      if (!button.isDimming) {
        button.isDimming = true;
        button.dimmingUp = !button.dimmingUp;
        button.dimTimer = now;
        debugPrint("[Light pin %d] Dim %s", button.pin, button.dimmingUp ? "UP" : "DOWN");
      }

      if (now - button.dimTimer >= DIM_STEP_MS) {
        button.dimTimer = now;
        sendLightDim(button);
      }
    }
  }

  if (currentState == HIGH && button.isPressed) {
    button.isPressed = false;
    debugPrint("[Light pin %d] Released after %lu ms", button.pin, now - button.pressStartTime);

    if (!button.ignorePress && button.stateKnown && !button.isDimming && button.wasOnAtPress) {
      sendLightOff(button);
    }

    button.isDimming = false;
    button.ignorePress = false;
  }
}

void sendLightDim(LightButton &button) {
  for (int destinationIndex = 0; destinationIndex < LIGHT_DESTINATION_SLOTS; destinationIndex++) {
    LightDestination &destination = button.destinations[destinationIndex];
    if (destination.receiverMac == nullptr) {
      continue;
    }

    const LightPacket packet = LightRtl::maskedWrite(
      button.dimmingUp ? destination.inc_addr : destination.dec_addr,
      destination.mask,
      button.dimmingUp ? destination.incrementBits : destination.decrementBits);
    sendLightPacket(button, destination, packet);
  }
}

void sendLightOn(LightButton &button) {
  for (int destinationIndex = 0; destinationIndex < LIGHT_DESTINATION_SLOTS; destinationIndex++) {
    LightDestination &destination = button.destinations[destinationIndex];
    if (destination.receiverMac == nullptr) {
      continue;
    }

    // The FPGA resets its initial duty to 0. Send it before every turn-on, so an
    // FPGA that started late or restarted does not turn the light on dark.
    // Only disabled channels load it; lights that are already on do not change.
    sendLightPacket(button, destination, LightRtl::initialDuty(destination.initialDuty));
    const LightPacket packet = LightRtl::maskedWrite(
      destination.on_off_addr, destination.mask, destination.enableBits);
    sendLightPacket(button, destination, packet);
  }
}

void sendLightBrightness(LightButton &button) {
  for (int destinationIndex = 0; destinationIndex < LIGHT_DESTINATION_SLOTS; destinationIndex++) {
    LightDestination &destination = button.destinations[destinationIndex];
    if (destination.receiverMac == nullptr) {
      continue;
    }

    const LightPacket packet = LightRtl::initialDuty(destination.initialDuty);
    sendLightPacket(button, destination, packet);
  }
}

void sendLightOff(LightButton &button) {
  for (int destinationIndex = 0; destinationIndex < LIGHT_DESTINATION_SLOTS; destinationIndex++) {
    LightDestination &destination = button.destinations[destinationIndex];
    if (destination.receiverMac == nullptr) {
      continue;
    }

    const LightPacket packet = LightRtl::maskedWrite(
      destination.on_off_addr, destination.mask, destination.disableBits);
    sendLightPacket(button, destination, packet);
  }
}

void sendLightPacket(LightButton &button, LightDestination &destination, const LightPacket &packet) {
  if (lightWriteCount == LIGHT_WRITE_QUEUE_SIZE) {
    Serial.println("[LIGHT] Write queue full; command dropped, state not changed");
    return;
  }
  const size_t tail = (lightWriteHead + lightWriteCount) % LIGHT_WRITE_QUEUE_SIZE;
  lightWrites[tail] = {&button, &destination, packet, millis()};
  ++lightWriteCount;
}

void printLightResult(LightButton &button, LightDestination &destination, const LightPacket &packet, esp_err_t result) {
  char label[24];
  snprintf(label, sizeof(label), "LIGHT pin %d", button.pin);
  printSend(label, destination.receiverName, destination.receiverMac, packet.bytes, packet.size, result);
}

int getLightButtonState(LightButton &button) {
  int reading = digitalRead(button.pin);

  if (reading != button.lastButtonState) {
    button.lastDebounceTime = millis();
  }

  if ((millis() - button.lastDebounceTime) > DEBOUNCE_MS) {
    if (reading != button.buttonState) {
      button.buttonState = reading;
    }
  }

  button.lastButtonState = reading;
  return button.buttonState;
}

// ============================================================
// Blind state machine
// ============================================================
void handleBlindButton(Blind &blind, BlindButton &button) {
  int currentState = getBlindButtonState(button);
  unsigned long now = millis();
  uint8_t addr = button.goingUp ? blind.addrUp : blind.addrDown;

  if (currentState == LOW && !button.isPressed) {
    button.isPressed = true;
    button.pressStartTime = now;
    button.holdActive = false;
    button.wasStopPress = false;

    if (blind.motion != STOPPED) {
      debugPrint("[Blind pin %d] %s pressed while moving - full stop",
        button.pin, button.goingUp ? "UP" : "DOWN");
      sendBlindBothStop(blind, button);
      button.wasStopPress = true;
      return;
    }

    if (blind.stopRepeatsLeft > 0) {
      // Earlier stops may have been lost. Cancel the remaining repeats, but make
      // sure the opposite direction is off before starting this one.
      blind.stopRepeatsLeft = 0;
      sendBlindCommandPacket(blind, button.goingUp ? blind.addrDown : blind.addrUp, 0x00);
    }

    blind.motion = button.goingUp ? GOING_UP : GOING_DOWN;
    if (pendingBlindRead == &blind) blindReadOutdated = true;
    blind.moveStartedAt = now;
    blind.lastMoveSentAt = now;
    blind.moveRepeatsLeft = BLIND_MOVE_REPEATS;
    debugPrint("[Blind pin %d] Press - MOVE %s addr=0x%02X", button.pin, button.goingUp ? "UP" : "DOWN", addr);
    sendBlindCommandPacket(blind, addr, 0x01);
  }

  if (currentState == LOW && button.isPressed && !button.wasStopPress) {
    unsigned long heldMs = now - button.pressStartTime;
    if (heldMs > BLIND_TAP_MAX_MS && !button.holdActive) {
      button.holdActive = true;
      debugPrint("[Blind pin %d] Hold active addr=0x%02X", button.pin, addr);
    }
  }

  if (currentState == HIGH && button.isPressed) {
    button.isPressed = false;

    if (button.wasStopPress) {
      button.wasStopPress = false;
      debugPrint("[Blind pin %d] Stop press released - ignored", button.pin);
      return;
    }

    if (button.holdActive) {
      debugPrint("[Blind pin %d] Hold released - STOP addr=0x%02X", button.pin, addr);
      stopBlind(blind);
      button.holdActive = false;
    } else {
      debugPrint("[Blind pin %d] Tap released - movement continues", button.pin);
    }
  }
}

void sendBlindCommandPacket(Blind &blind, uint8_t addr, uint8_t data) {
  const uint8_t payload[] = {data};
  sendBlindRawPacket(blind, addr, 0x00, payload);
}

void sendBlindRawPacket(Blind &blind, uint8_t addr, uint8_t length, const uint8_t data[]) {
  const size_t dataBytes = (size_t)length + 1;
  const size_t packetBytes = 3 + dataBytes + 1;

  if (packetBytes > MAX_PACKET_BYTES) {
    Serial.println("[BLINDS] Packet too large");
    return;
  }

  uint8_t packet[MAX_PACKET_BYTES];
  packet[0] = PACKET_HEADER;
  packet[1] = addr;
  packet[2] = length;
  memcpy(&packet[3], data, dataBytes);
  packet[3 + dataBytes] = PACKET_EOP;

  const esp_err_t result = esp_now_send(blind.receiverMac, packet, packetBytes);
  char label[48];
  snprintf(label, sizeof(label), "BLINDS %s", blind.name);
  printSend(label, blind.receiverName, blind.receiverMac, packet, packetBytes, result);
}

uint8_t blindTravelSeconds(const Blind &blind) {
  if (blind.travelSeconds < 1) return 1;
  return blind.travelSeconds > BLIND_TRAVEL_MAX_S ? BLIND_TRAVEL_MAX_S : blind.travelSeconds;
}

// Startup only: switching setup off and on makes the blind open and close fully.
void sendBlindInitPacket(Blind &blind) {
  const uint16_t travelLimit = blindTravelSeconds(blind) * 500U;
  const uint8_t payload[] = {lowByte(travelLimit), highByte(travelLimit), 0x00};
  debugPrint("[BLINDS %s] Startup: setup off, then on; addr=0x%02X travel=%u s (%u steps of 2 ms)",
    blind.name, blind.addrBase, blindTravelSeconds(blind), travelLimit);
  sendBlindRawPacket(blind, blind.addrBase, 0x02, payload);
  sendBlindEnablePacket(blind);
}

void sendBlindEnablePacket(Blind &blind) {
  // 500 steps of 2 ms per second, low byte first.
  const uint16_t travelLimit = blindTravelSeconds(blind) * 500U;
  const uint8_t payload[] = {lowByte(travelLimit), highByte(travelLimit), 0x01};
  sendBlindRawPacket(blind, blind.addrBase, 0x02, payload);
}

// Covers a lost setup packet and a restarted FPGA. A blind that is already set up
// does not react; one that lost its setup opens and closes fully, as at startup.
// Blinds take turns, so the receiver queue never gets a burst.
void resendBlindSetup() {
  static unsigned long lastSentAt = millis();
  static int nextBlind = 0;
  const unsigned long interval = BLIND_SETUP_RESEND_MS / (NUM_BLINDS > 0 ? NUM_BLINDS : 1);

  if (NUM_BLINDS == 0 || millis() - lastSentAt < interval) {
    return;
  }
  lastSentAt = millis();
  sendBlindEnablePacket(myBlinds[nextBlind]);
  nextBlind = (nextBlind + 1) % (NUM_BLINDS > 0 ? NUM_BLINDS : 1);
}

void sendBlindBothStop(Blind &blind, BlindButton &triggeringButton) {
  stopBlind(blind);
  BlindButton &otherButton = triggeringButton.goingUp ? blind.btnDown : blind.btnUp;
  otherButton.wasStopPress = true;
}

void sendBlindStopPackets(Blind &blind) {
  sendBlindCommandPacket(blind, blind.addrUp, 0x00);
  sendBlindCommandPacket(blind, blind.addrDown, 0x00);
  blind.lastStopSentAt = millis();
}

void stopBlind(Blind &blind) {
  sendBlindStopPackets(blind);
  blind.stopRepeatsLeft = BLIND_STOP_REPEATS;
  blind.moveRepeatsLeft = 0; // A late repeat would start the blind again
  blind.motion = STOPPED;
}

// Repeats stop commands and ends a movement that is overdue.
void serviceBlind(Blind &blind) {
  const unsigned long now = millis();

  if (blind.stopRepeatsLeft > 0 && now - blind.lastStopSentAt >= BLIND_STOP_REPEAT_MS) {
    --blind.stopRepeatsLeft;
    debugPrint("[BLINDS %s] Repeating stop, %u left", blind.name, blind.stopRepeatsLeft);
    sendBlindStopPackets(blind);
  }

  if (blind.moveRepeatsLeft > 0 && now - blind.lastMoveSentAt >= BLIND_MOVE_REPEAT_MS) {
    --blind.moveRepeatsLeft;
    debugPrint("[BLINDS %s] Repeating move, %u left", blind.name, blind.moveRepeatsLeft);
    blind.lastMoveSentAt = now;
    sendBlindCommandPacket(blind, blind.motion == GOING_UP ? blind.addrUp : blind.addrDown, 0x01);
  }

  if (blind.motion != STOPPED && now - blind.moveStartedAt >= blindTravelSeconds(blind) * 1000UL + BLIND_TRAVEL_MARGIN_MS) {
    debugPrint("[BLINDS %s] Travel time over - STOP", blind.name);
    stopBlind(blind);
  }
}

void startBlindRead(Blind &blind) {
  const uint8_t request[] = {0xB4, blind.addrUp, 0x01}; // Up and down, two bytes
  blind.lastReadAt = millis();
  blindReadStartedAt = blind.lastReadAt;
  blindReadOutdated = false;
  if (esp_now_send(blind.receiverMac, request, sizeof(request)) == ESP_OK) pendingBlindRead = &blind;
}

// The FPGA clears a command when the blind reaches the end, or while it ignores the
// buttons after a restart. Then the next press must move the blind, not stop it.
void serviceBlindReadback() {
  const unsigned long now = millis();
  BlindReplyEvent event;
  while (xQueueReceive(blindReplyQueue, &event, 0) == pdTRUE) {
    if (pendingBlindRead == nullptr || memcmp(event.mac, pendingBlindRead->receiverMac, 6) != 0 ||
        event.bytes[0] != 0x87 || event.bytes[BLIND_REPLY_SIZE - 1] != 0x6D) continue;
    Blind &blind = *pendingBlindRead;
    pendingBlindRead = nullptr;
    blind.readsMissed = 0;
    if (!blindReadOutdated && blind.motion != STOPPED && event.bytes[1] == 0 && event.bytes[2] == 0) {
      debugPrint("[BLINDS %s] FPGA reports the movement has ended", blind.name);
      blind.motion = STOPPED;
    }
  }
  if (pendingBlindRead != nullptr) {
    if (now - blindReadStartedAt < BLIND_READ_TIMEOUT_MS) return;
    Blind &blind = *pendingBlindRead;
    pendingBlindRead = nullptr;
    if (++blind.readsMissed >= BLIND_READ_MAX_MISSED) {
      Serial.printf("[BLINDS %s] FPGA does not answer; using the travel time only\n", blind.name);
    }
  }
  for (int i = 0; i < NUM_BLINDS; i++) {
    Blind &blind = myBlinds[i];
    if (blind.readsMissed >= BLIND_READ_MAX_MISSED) {
      if (now - blind.lastReadAt < BLIND_READ_PAUSE_MS) continue;
      blind.readsMissed = 0;
    }
    // After the repeats, so a lost first packet does not look like an ended movement.
    if (blind.motion != STOPPED && blind.moveRepeatsLeft == 0 &&
        now - blind.lastMoveSentAt >= BLIND_MOVE_REPEAT_MS && now - blind.lastReadAt >= BLIND_READ_MS) {
      startBlindRead(blind);
      return;
    }
  }
}

int getBlindButtonState(BlindButton &button) {
  int reading = digitalRead(button.pin);

  if (reading != button.lastButtonState) {
    button.lastDebounceTime = millis();
  }

  unsigned long debounceMs = (reading == HIGH && button.buttonState == LOW) ? BLIND_RELEASE_DEBOUNCE_MS : DEBOUNCE_MS;
  if ((millis() - button.lastDebounceTime) > debounceMs) {
    if (reading != button.buttonState) {
      button.buttonState = reading;
    }
  }

  button.lastButtonState = reading;
  return button.buttonState;
}

// ============================================================
// ESP-NOW send callback
// ============================================================
void onSendCallback(const wifi_tx_info_t *info, esp_now_send_status_t status) {
  // Only failures: a line for every delivered packet would fill the monitor.
  if (status != ESP_NOW_SEND_SUCCESS) Serial.println("[ESP-NOW] Delivery: Failed");
}