// ============================================================================
// BATAK Wireless Target Pod Firmware (Identical firmware for all 10 Pods!)
// Board: ESP32-C3 SuperMini ("ESP32C3 Dev Module" in Arduino IDE)
//
// Safe Pinout (avoids ESP32-C3 strapping & USB pins):
//   GPIO 3 -> Arcade Button Microswitch (wired to GND, internal pull-up)
//   GPIO 4 -> 3m WS2812B Strip Data (180 LEDs, via 74AHCT125 + 330R)
//   GPIO 5 -> Button WS2812B Ring Data (8 LEDs, via 74AHCT125 + 330R)
//   GPIO 8 -> Onboard Blue Status LED (Active LOW on C3 SuperMini)
// ============================================================================

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#include "BatakProtocol.h"
#include "Ws2812Driver.h"

// ---------------------- HARDWARE CONFIGURATION ------------------------------
#define PIN_BUTTON 3
#define PIN_STRIP_LEDS 4
#define PIN_BTN_LEDS 5
#define PIN_ONBOARD_LED 8

#define NUM_STRIP_LEDS 120 // Your long LED strip: 120 LEDs
#define NUM_BTN_LEDS 10    // Your button dome ring: 10 LEDs
#define MAX_POD_CURRENT_MA                                                     \
  820 // Safe 0.82A cap for 5V 1A SMPS (increase to 2500 if using 5V 3A-5A)

// Comet / Travel Pulse tuning (Style A: travels across strip toward button)
#define COMET_TAIL_LEDS 16.0f   // Length of trailing glow behind pulse head
#define DEBOUNCE_COOLDOWN_MS 45 // Switch bounce lock-out after leading edge
#define FEEDBACK_FLASH_MS 320   // Green (hit) / Red (wrong or miss) flash time
#define RENDER_INTERVAL_MS 10   // 100 FPS smooth strip rendering

// Note for ESP32-C3 SuperMini ceramic antenna: 11 dBm gives cleanest signal
// without front-end reflection on compact C3 SuperMini boards.
#define POD_WIFI_TX_POWER WIFI_POWER_11dBm

// ---------------------- POD STATE MACHINE -----------------------------------
enum PodVisualState : uint8_t {
  POD_LOBBY = 0,       // Calm breathing Blue (or Amber/Purple if unpaired ID=0)
  POD_COUNTDOWN,       // 3 - 2 - 1 - GO!
  POD_GAME_IDLE,       // Solid Blue button, 3m strip Off
  POD_GAME_ACTIVE,     // Style A incoming travel pulse + Active button color
  POD_FLASH_HIT_GREEN, // Correct hit! Button glows Green, strip burst -> Idle
                       // Blue
  POD_FLASH_WRONG_RED, // Wrong press or timeout! Button glows Red -> Idle Blue
  POD_GAME_OVER,       // End-of-game celebration wave -> Lobby
  POD_TEST_SWEEP       // Diagnostic sweep triggered from Web Dashboard
};

// ---------------------- GLOBALS ---------------------------------------------
Preferences prefs;
Ws2812Strip<NUM_STRIP_LEDS> stripLeds;
Ws2812Strip<NUM_BTN_LEDS> btnLeds;

uint8_t myMac[6] = {0};
uint8_t masterMac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
bool hasMasterMac = false;
uint8_t podId = 0; // 0 = Unassigned, 1..10 = Paired Pod ID
uint16_t txSeq = 0;

// Live settings synced from Master
uint8_t cfgActiveR = 255; // Default: Bright Yellow / Amber
uint8_t cfgActiveG = 180;
uint8_t cfgActiveB = 0;
uint8_t cfgBrightness = 205; // ~80% default brightness
uint8_t cfgFlags = 0;        // Bit0: reverse strip, Bit1: keep button blue

// Game / animation timing
PodVisualState podState = POD_LOBBY;
PodVisualState returnState = POD_GAME_IDLE;
uint16_t activeRoundId = 0;
uint32_t activeDurationMs = 1500;
uint32_t stateStartMs = 0;
uint8_t countdownStep = 3;
float caughtStripPos = 0.0f; // LED index where pulse was caught on hit

// Pending retry for critical HIT message so wireless interference never drops a
// point
bool pendingHitRetry = false;
uint32_t hitRetryAtMs = 0;
uint16_t hitRetryRoundId = 0;
uint32_t hitRetryReactionMs = 0;

// Debounce tracking
bool btnPrevPressed = false;
uint32_t lastBtnEdgeMs = 0;

// Timing trackers
uint32_t lastRenderMs = 0;
uint32_t lastHeartbeatMs = 0;

// Single-item lock-free RX queue from ESP-NOW callback to main loop
struct RxItem {
  volatile bool valid;
  uint8_t srcMac[6];
  BatakPacket pkt;
};
#define RX_QUEUE_SIZE 8
RxItem rxQueue[RX_QUEUE_SIZE];
volatile uint8_t rxHead = 0;
volatile uint8_t rxTail = 0;

// ---------------------- ESP-NOW HELPERS -------------------------------------
void ensurePeerRegistered(const uint8_t *mac) {
  if (esp_now_is_peer_exist(mac)) {
    return;
  }
  esp_now_peer_info_t peerInfo;
  memset(&peerInfo, 0, sizeof(peerInfo));
  memcpy(peerInfo.peer_addr, mac, 6);
  peerInfo.channel = BATAK_WIFI_CHANNEL;
  peerInfo.encrypt = false;
  peerInfo.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&peerInfo);
}

void sendToMaster(BatakMsgType type, uint16_t roundId = 0, uint32_t param32 = 0,
                  uint8_t extra = 0) {
  BatakPacket pkt;
  memset(&pkt, 0, sizeof(pkt));
  pkt.msgType = (uint8_t)type;
  pkt.podId = podId;
  pkt.seq = ++txSeq;
  pkt.roundId = roundId;
  pkt.param32 = param32;
  pkt.extra = extra;
  memcpy(pkt.targetMac, myMac, 6);
  batakFinalizePacket(pkt);

  const uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  const uint8_t *dest = hasMasterMac ? masterMac : bcast;
  ensurePeerRegistered(dest);
  esp_now_send(dest, reinterpret_cast<const uint8_t *>(&pkt), sizeof(pkt));
}

#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
void onEspNowRecv(const esp_now_recv_info_t *info, const uint8_t *data,
                  int len) {
  const uint8_t *srcMac = info->src_addr;
#else
void onEspNowRecv(const uint8_t *srcMac, const uint8_t *data, int len) {
#endif
  BatakPacket incoming;
  if (!batakValidatePacket(data, len, incoming)) {
    return;
  }
  // Ignore packets from other pods (only accept Master -> Pod message range
  // 0x10..0x3F)
  if (incoming.msgType < 0x10 || incoming.msgType > 0x3F) {
    return;
  }

  uint8_t nextHead = (uint8_t)((rxHead + 1) % RX_QUEUE_SIZE);
  if (nextHead != rxTail) {
    memcpy((void *)rxQueue[rxHead].srcMac, srcMac, 6);
    memcpy((void *)&rxQueue[rxHead].pkt, &incoming, sizeof(BatakPacket));
    rxQueue[rxHead].valid = true;
    rxHead = nextHead;
  }
}

// ---------------------- CONFIG & PAIRING ------------------------------------
void savePodId(uint8_t newId) {
  if (newId > BATAK_MAX_PODS) {
    return;
  }
  podId = newId;
  prefs.begin("batak_pod", false);
  prefs.putUChar("pod_id", podId);
  prefs.end();
  Serial.printf("[POD] Assigned new Pod ID: %u\n", podId);
}

void applyMasterConfig(const BatakPacket &pkt) {
  cfgActiveR = pkt.r;
  cfgActiveG = pkt.g;
  cfgActiveB = pkt.b;
  if (pkt.brightness >= 20) {
    cfgBrightness = pkt.brightness;
  }
  cfgFlags = (uint8_t)(pkt.flags &
                       (BATAK_FLAG_REVERSE_STRIP | BATAK_FLAG_KEEP_BTN_BLUE));
}

bool isPacketForMe(const BatakPacket &pkt) {
  if (pkt.flags & BATAK_FLAG_USE_TARGET_MAC) {
    return batakMacEquals(pkt.targetMac, myMac);
  }
  if (pkt.podId == BATAK_POD_ALL) {
    return true;
  }
  return (podId >= 1 && pkt.podId == podId);
}

// ---------------------- PACKET PROCESSING -----------------------------------
void handleMasterPacket(const uint8_t *srcMac, const BatakPacket &pkt) {
  // Learn Master unicast MAC automatically
  if (!hasMasterMac || !batakMacEquals(masterMac, srcMac)) {
    memcpy(masterMac, srcMac, 6);
    hasMasterMac = true;
    ensurePeerRegistered(masterMac);
  }

  uint32_t now = millis();

  switch (pkt.msgType) {
  case MSG_PING:
    applyMasterConfig(pkt);
    break;

  case MSG_CONFIG:
    applyMasterConfig(pkt);
    break;

  case MSG_ASSIGN_ID:
    if (batakMacEquals(pkt.targetMac, myMac)) {
      savePodId(pkt.extra);
      podState = POD_TEST_SWEEP;
      returnState = POD_LOBBY;
      stateStartMs = now;
      sendToMaster(MSG_HEARTBEAT, 0, now, 0);
    }
    break;

  case MSG_TEST_POD:
    if (isPacketForMe(pkt)) {
      returnState = (podState == POD_GAME_IDLE) ? POD_GAME_IDLE : POD_LOBBY;
      podState = POD_TEST_SWEEP;
      stateStartMs = now;
    }
    break;

  case MSG_GAME_LOBBY:
    applyMasterConfig(pkt);
    podState = POD_LOBBY;
    stateStartMs = now;
    break;

  case MSG_COUNTDOWN:
    applyMasterConfig(pkt);
    if (podId >= 1) {
      countdownStep = pkt.extra;
      podState = (countdownStep == 0) ? POD_GAME_IDLE : POD_COUNTDOWN;
      stateStartMs = now;
    }
    break;

  case MSG_GAME_IDLE:
    applyMasterConfig(pkt);
    if (podId >= 1) {
      podState = POD_GAME_IDLE;
      returnState = POD_GAME_IDLE;
      stateStartMs = now;
    }
    break;

  case MSG_ACTIVATE:
    applyMasterConfig(pkt);
    if (podId >= 1 && pkt.podId == podId) {
      // Deduplicate retry if already active on the exact same roundId
      if (podState == POD_GAME_ACTIVE && activeRoundId == pkt.roundId) {
        sendToMaster(MSG_ACK_ACTIVATE, activeRoundId, activeDurationMs);
        break;
      }
      // If we already hit this roundId (Master retry arrived mid-flight),
      // re-send HIT!
      if (hitRetryRoundId == pkt.roundId && pkt.roundId != 0) {
        sendToMaster(MSG_HIT, hitRetryRoundId, hitRetryReactionMs);
        break;
      }
      activeRoundId = pkt.roundId;
      activeDurationMs = (pkt.param32 >= 200) ? pkt.param32 : 1500;
      podState = POD_GAME_ACTIVE;
      returnState = POD_GAME_IDLE;
      stateStartMs = now;
      sendToMaster(MSG_ACK_ACTIVATE, activeRoundId, activeDurationMs);
    } else if (podId >= 1 && podState == POD_GAME_ACTIVE) {
      // Another pod was activated -> ensure we return cleanly to Idle Blue
      podState = POD_GAME_IDLE;
      stateStartMs = now;
    }
    break;

  case MSG_DEACTIVATE:
    if (isPacketForMe(pkt)) {
      if (pkt.extra == 1 && podState == POD_GAME_ACTIVE) {
        // Timeout red flash
        podState = POD_FLASH_WRONG_RED;
        returnState = POD_GAME_IDLE;
        stateStartMs = now;
      } else if (podState == POD_GAME_ACTIVE) {
        podState = POD_GAME_IDLE;
        stateStartMs = now;
      }
    }
    break;

  case MSG_GAME_OVER:
    if (podId >= 1) {
      podState = POD_GAME_OVER;
      returnState = POD_LOBBY;
      stateStartMs = now;
    }
    break;

  default:
    break;
  }
}

// ---------------------- BUTTON HANDLING (<1ms latency) ----------------------
void pollButton() {
  uint32_t now = millis();
  bool rawPressed = (digitalRead(PIN_BUTTON) == LOW);

  // Leading-edge detection with bounce lockout
  if (rawPressed && !btnPrevPressed &&
      (now - lastBtnEdgeMs >= DEBOUNCE_COOLDOWN_MS)) {
    lastBtnEdgeMs = now;
    btnPrevPressed = true;

    if (podState == POD_GAME_ACTIVE) {
      // CORRECT HIT! Compute exact local reaction time in milliseconds
      uint32_t reactionMs = now - stateStartMs;
      if (reactionMs > activeDurationMs) {
        reactionMs = activeDurationMs;
      }

      // Compute exact strip position where the player caught the pulse
      float progress = (float)reactionMs / (float)activeDurationMs;
      if (progress > 1.0f)
        progress = 1.0f;
      bool rev = (cfgFlags & BATAK_FLAG_REVERSE_STRIP) != 0;
      caughtStripPos = rev ? (progress * (float)(NUM_STRIP_LEDS - 1))
                           : ((1.0f - progress) * (float)(NUM_STRIP_LEDS - 1));

      podState = POD_FLASH_HIT_GREEN;
      returnState = POD_GAME_IDLE;
      stateStartMs = now;

      // Transmit immediately + schedule 1 fast duplicate after 9ms for RF
      // reliability
      sendToMaster(MSG_HIT, activeRoundId, reactionMs);
      pendingHitRetry = true;
      hitRetryAtMs = now + 9;
      hitRetryRoundId = activeRoundId;
      hitRetryReactionMs = reactionMs;

    } else if (podState == POD_GAME_IDLE) {
      // WRONG BUTTON PRESS! Flash Red locally, notify Master (0 score penalty)
      podState = POD_FLASH_WRONG_RED;
      returnState = POD_GAME_IDLE;
      stateStartMs = now;
      sendToMaster(MSG_WRONG_PRESS, activeRoundId, 0);

    } else if (podState == POD_LOBBY) {
      // Lobby / Unpaired tap -> enables 1-click "Press Pod Button to Pair" on
      // Dashboard!
      sendToMaster(MSG_PAIR_TAP, 0, now, podId);
    }
  } else if (!rawPressed && btnPrevPressed &&
             (now - lastBtnEdgeMs >= DEBOUNCE_COOLDOWN_MS)) {
    btnPrevPressed = false;
    lastBtnEdgeMs = now;
  }
}

// ---------------------- LED ANIMATION ENGINE (100 FPS) ----------------------
// Helper: draw anti-aliased comet along the 3m strip
void renderStyleAComet(float progress, RgbColor color, bool reverseDir) {
  stripLeds.clear();
  if (progress < 0.0f)
    progress = 0.0f;
  if (progress > 1.0f)
    progress = 1.0f;

  // Default (reverseDir == false): LED 179 (far end) -> LED 0 (at button)
  float headPos = reverseDir
                      ? (progress * (float)(NUM_STRIP_LEDS - 1))
                      : ((1.0f - progress) * (float)(NUM_STRIP_LEDS - 1));

  // Direction of trailing tail (+1 when moving 179->0, -1 when moving 0->179)
  float tailSign = reverseDir ? -1.0f : 1.0f;

  for (int i = 0; i < NUM_STRIP_LEDS; i++) {
    float delta = ((float)i - headPos) * tailSign;
    float intensity = 0.0f;

    if (delta >= -1.4f && delta < 0.0f) {
      // Soft anti-aliased leading edge (1.4 pixels ahead of head center)
      intensity = 1.0f + (delta / 1.4f);
    } else if (delta >= 0.0f && delta <= COMET_TAIL_LEDS) {
      // Smooth quadratic decay tail behind the traveling pulse
      float norm = 1.0f - (delta / COMET_TAIL_LEDS);
      intensity = norm * norm;
    }

    if (intensity > 0.005f) {
      uint8_t s = (uint8_t)(intensity * 255.0f);
      RgbColor px = scaleRgb(color, s);
      // Add subtle white-hot core right at the leading tip for crisp visibility
      if (delta >= -0.6f && delta <= 1.2f) {
        uint8_t coreBoost = (uint8_t)((1.0f - fabs(delta) / 1.8f) * 90.0f);
        px.r = (px.r + coreBoost > 255) ? 255 : (px.r + coreBoost);
        px.g = (px.g + coreBoost > 255) ? 255 : (px.g + coreBoost);
        px.b = (px.b + coreBoost > 255) ? 255 : (px.b + coreBoost);
      }
      stripLeds.setPixel(i, px);
    }
  }
}

void updateAnimations(uint32_t now) {
  uint32_t elapsed = now - stateStartMs;

  // State timeouts
  if (podState == POD_GAME_ACTIVE && elapsed >= activeDurationMs) {
    // Player missed the reaction window -> brief Red flash then back to Idle
    // Blue
    podState = POD_FLASH_WRONG_RED;
    returnState = POD_GAME_IDLE;
    stateStartMs = now;
    elapsed = 0;
    sendToMaster(MSG_TIMEOUT_DONE, activeRoundId, activeDurationMs);
  } else if ((podState == POD_FLASH_HIT_GREEN ||
              podState == POD_FLASH_WRONG_RED) &&
             elapsed >= FEEDBACK_FLASH_MS) {
    podState = returnState;
    stateStartMs = now;
    elapsed = 0;
  } else if (podState == POD_GAME_OVER && elapsed >= 1800) {
    podState = POD_LOBBY;
    stateStartMs = now;
    elapsed = 0;
  } else if (podState == POD_TEST_SWEEP && elapsed >= 1100) {
    podState = returnState;
    stateStartMs = now;
    elapsed = 0;
  }

  // Render current visual state
  switch (podState) {
  case POD_LOBBY: {
    stripLeds.clear();
    // Smooth sine-like triangle wave breathing
    uint16_t phase = (uint16_t)((now / 6U) & 0x1FFU); // 0..511
    uint8_t wave = (phase < 256) ? (uint8_t)phase : (uint8_t)(511 - phase);
    uint8_t lvl = 28 + (uint8_t)(((uint16_t)wave * 150U) >> 8);

    if (podId == 0) {
      // Unassigned pod: gentle Purple/Amber alternating pulse so installer
      // spots it
      btnLeds.fill(makeRgb(lvl, (uint8_t)(lvl / 5), lvl));
    } else {
      // Paired pod in standby lobby: calm breathing Blue
      btnLeds.fill(makeRgb(0, (uint8_t)(lvl / 5), lvl));
    }
    break;
  }

  case POD_COUNTDOWN: {
    stripLeds.clear();
    RgbColor c = makeRgb(0, 60, 255);
    if (countdownStep == 3)
      c = makeRgb(255, 30, 0);
    else if (countdownStep == 2)
      c = makeRgb(255, 130, 0);
    else if (countdownStep == 1)
      c = makeRgb(255, 230, 0);
    btnLeds.fill(c);
    // Light first 12 pixels near button as a ready gauge
    bool rev = (cfgFlags & BATAK_FLAG_REVERSE_STRIP) != 0;
    for (int i = 0; i < 12; i++) {
      int idx = rev ? (NUM_STRIP_LEDS - 1 - i) : i;
      stripLeds.setPixel(idx, scaleRgb(c, 150));
    }
    break;
  }

  case POD_GAME_IDLE: {
    // Idle during game: Solid Blue button, 3m strip completely Off
    stripLeds.clear();
    btnLeds.fill(makeRgb(0, 55, 255));
    break;
  }

  case POD_GAME_ACTIVE: {
    // Style A: Incoming Comet on 3m strip synced to activeDurationMs
    float progress = (float)elapsed / (float)activeDurationMs;
    bool rev = (cfgFlags & BATAK_FLAG_REVERSE_STRIP) != 0;
    RgbColor activeCol = makeRgb(cfgActiveR, cfgActiveG, cfgActiveB);

    renderStyleAComet(progress, activeCol, rev);

    if (cfgFlags & BATAK_FLAG_KEEP_BTN_BLUE) {
      btnLeds.fill(makeRgb(0, 55, 255));
    } else {
      // Fast subtle energy pulse (85%..100%) on the Active Button color
      uint8_t fastPhase = (uint8_t)((now * 2U) & 0xFFU);
      uint8_t tri =
          (fastPhase < 128) ? (fastPhase * 2) : ((255 - fastPhase) * 2);
      uint8_t boost = 215 + (uint8_t)(((uint16_t)tri * 40U) >> 8);
      btnLeds.fill(scaleRgb(activeCol, boost));
    }
    break;
  }

  case POD_FLASH_HIT_GREEN: {
    // Button glows crisp Green!
    btnLeds.fill(makeRgb(0, 255, 35));
    stripLeds.clear();
    // Quick expanding green catch burst on the strip for the first 180 ms
    if (elapsed < 180) {
      uint8_t fade = (uint8_t)(255U - (elapsed * 255U) / 180U);
      int center = (int)(caughtStripPos + 0.5f);
      int spread = (int)(elapsed / 18U);
      for (int d = -6; d <= 6; d++) {
        uint8_t amp = (uint8_t)((fade * (7 - abs(d))) / 7);
        stripLeds.addPixel(center + d + spread,
                           makeRgb(0, amp, (uint8_t)(amp / 6)));
        stripLeds.addPixel(center + d - spread,
                           makeRgb(0, amp, (uint8_t)(amp / 6)));
      }
    }
    break;
  }

  case POD_FLASH_WRONG_RED: {
    // Wrong button press or timeout -> Button glows Red, strip Off
    stripLeds.clear();
    btnLeds.fill(makeRgb(255, 0, 0));
    break;
  }

  case POD_GAME_OVER: {
    // Celebratory Cyan/Gold wave along button & first 30 LEDs
    stripLeds.clear();
    uint8_t pulse = (uint8_t)(255U - ((elapsed * 220U) / 1800U));
    btnLeds.fill(makeRgb(0, pulse, pulse));
    int pos = (int)((elapsed * (NUM_STRIP_LEDS - 1)) / 900U) % NUM_STRIP_LEDS;
    for (int k = -10; k <= 10; k++) {
      uint8_t amp = (uint8_t)((pulse * (11 - abs(k))) / 11);
      stripLeds.setPixel(pos + k, makeRgb(0, amp, amp));
    }
    break;
  }

  case POD_TEST_SWEEP: {
    // Quick Cyan sweep up the 3m strip + Green/Yellow button blink to verify
    // wiring
    float p = (float)elapsed / 1100.0f;
    bool rev = (cfgFlags & BATAK_FLAG_REVERSE_STRIP) != 0;
    renderStyleAComet(p, makeRgb(0, 230, 255), rev);
    btnLeds.fill(((elapsed / 140U) & 1U) ? makeRgb(0, 255, 60)
                                         : makeRgb(255, 190, 0));
    break;
  }
  }

  // Push both LED buffers through the 2500mA real-time current limiter
  showPowerLimited(stripLeds, btnLeds, cfgBrightness, MAX_POD_CURRENT_MA);

  // Heartbeat blink on C3 SuperMini onboard LED (GPIO 8, active LOW)
  digitalWrite(PIN_ONBOARD_LED, (podState == POD_GAME_ACTIVE)
                                    ? LOW
                                    : ((now % 1000 < 60) ? LOW : HIGH));
}

// ---------------------- ARDUINO SETUP & LOOP --------------------------------
void setup() {
  Serial.begin(115200);

  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_ONBOARD_LED, OUTPUT);
  digitalWrite(PIN_ONBOARD_LED, HIGH); // Off (Active LOW)

  // 2-second safe USB enumeration window
  for (int i = 0; i < 10; i++) {
    digitalWrite(PIN_ONBOARD_LED, (i & 1) ? LOW : HIGH);
    delay(200);
  }
  digitalWrite(PIN_ONBOARD_LED, HIGH);
  Serial.printf("\n[BOOT 1/4] USB CDC Ready (Reset Reason = %d)\n",
                (int)esp_reset_reason());

  // Load saved Pod ID (use false=read/write so NVS initializes cleanly on new
  // chips)
  prefs.begin("batak_pod", false);
  podId = prefs.getUChar("pod_id", 0);
  if (podId > BATAK_MAX_PODS)
    podId = 0;
  prefs.end();
  Serial.printf("[BOOT 2/4] NVS Ready (Pod ID = %u)\n", podId);

  // Initialize dual hardware RMT WS2812B outputs (keep LEDs OFF during Wi-Fi
  // cal!)
  stripLeds.begin(PIN_STRIP_LEDS);
  btnLeds.begin(PIN_BTN_LEDS);
  stripLeds.clear();
  btnLeds.clear();
  showPowerLimited(stripLeds, btnLeds, cfgBrightness, MAX_POD_CURRENT_MA);
  Serial.println("[BOOT 3/4] RMT LED Drivers Ready");

  // Start Wi-Fi STA + ESP-NOW at 8.5 dBm (sweet spot for C3 SuperMini antenna &
  // LDO)
  Serial.println("[BOOT 4a] Calling WiFi.mode(WIFI_STA)...");
  delay(30);

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
#if CONFIG_IDF_TARGET_ESP32C3 &&                                               \
    (!defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR < 3)
  phy_bbpll_en_usb(
      true); // Keep native USB-Serial/JTAG clock alive after esp_wifi_start()!
#endif
  digitalWrite(PIN_ONBOARD_LED,
               LOW); // Solid ON = WiFi.mode(WIFI_STA) succeeded!
  delay(400);
  digitalWrite(PIN_ONBOARD_LED, HIGH);
  Serial.println("[BOOT 4b] WiFi.mode OK -> setting TX power & channel...");

  esp_wifi_set_max_tx_power(34); // 34 * 0.25 dBm = 8.5 dBm
  WiFi.disconnect();
  WiFi.setSleep(false);
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(BATAK_WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
#if CONFIG_IDF_TARGET_ESP32C3 &&                                               \
    (!defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR < 3)
  phy_bbpll_en_usb(true);
#endif

  esp_wifi_get_mac(WIFI_IF_STA, myMac);
  Serial.println("[BOOT 4c] Channel OK -> calling esp_now_init()...");

  if (esp_now_init() != ESP_OK) {
    Serial.println("[ERR] ESP-NOW init failed! Rebooting...");
    delay(1000);
    ESP.restart();
  }
  esp_now_register_recv_cb(onEspNowRecv);

  const uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  ensurePeerRegistered(bcast);

  // Now safe to light button LEDs
  btnLeds.fill(makeRgb(0, 30, 120));
  showPowerLimited(stripLeds, btnLeds, cfgBrightness, MAX_POD_CURRENT_MA);

  stateStartMs = millis();
  sendToMaster(MSG_HEARTBEAT, 0, stateStartMs, 0);

  Serial.printf("\n=== BATAK Wireless Pod Ready ===\n");
  Serial.printf("MAC: %02X:%02X:%02X:%02X:%02X:%02X | Pod ID: %u | Ch: %d\n",
                myMac[0], myMac[1], myMac[2], myMac[3], myMac[4], myMac[5],
                podId, BATAK_WIFI_CHANNEL);
}

void loop() {
  // 1. Drain incoming ESP-NOW packets first
  while (rxTail != rxHead) {
    if (rxQueue[rxTail].valid) {
      uint8_t src[6];
      BatakPacket pkt;
      memcpy(src, (const void *)rxQueue[rxTail].srcMac, 6);
      memcpy(&pkt, (const void *)&rxQueue[rxTail].pkt, sizeof(BatakPacket));
      rxQueue[rxTail].valid = false;
      rxTail = (uint8_t)((rxTail + 1) % RX_QUEUE_SIZE);
      handleMasterPacket(src, pkt);
    } else {
      rxTail = (uint8_t)((rxTail + 1) % RX_QUEUE_SIZE);
    }
  }

  // 2. Poll physical arcade button with sub-millisecond responsiveness
  pollButton();

  uint32_t now = millis();

  // 3. Send fast duplicate retry for HIT packet so points are never lost
  if (pendingHitRetry && (int32_t)(now - hitRetryAtMs) >= 0) {
    pendingHitRetry = false;
    sendToMaster(MSG_HIT, hitRetryRoundId, hitRetryReactionMs);
  }

  // 4. Staggered 1 Hz heartbeat to Master + 3s USB Serial status print
  uint32_t hbInterval = 1000U + ((uint32_t)podId * 37U);
  if (now - lastHeartbeatMs >= hbInterval) {
    lastHeartbeatMs = now;
    sendToMaster(MSG_HEARTBEAT, activeRoundId, now, btnPrevPressed ? 1 : 0);

    static uint8_t serialTick = 0;
    if (++serialTick >= 3) {
      serialTick = 0;
      Serial.printf("[POD] Running | MAC: %02X:%02X:%02X:%02X:%02X:%02X | Pod "
                    "ID: %u | Master: %s\n",
                    myMac[0], myMac[1], myMac[2], myMac[3], myMac[4], myMac[5],
                    podId, hasMasterMac ? "LINKED" : "SEARCHING");
    }
  }

  // 5. Render smooth 100 FPS LED animations
  if (now - lastRenderMs >= RENDER_INTERVAL_MS) {
    lastRenderMs = now;
    updateAnimations(now);
  }
}
