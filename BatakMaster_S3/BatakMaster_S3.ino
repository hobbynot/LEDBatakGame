// ============================================================================
// BATAK Master Arena Controller Firmware
// Board: ESP32-S3 ("ESP32S3 Dev Module" in Arduino IDE)
//
// Features:
//   - Wi-Fi Access Point ("BATAK-Master" / pass: "batak1234", IP: 192.168.4.1)
//   - Simultaneous ESP-NOW locked on Channel 1 (<3ms latency, sleep disabled)
//   - Live HTML5 Dashboard with Server-Sent Events (SSE) real-time push
//   - Manages up to 10 Wireless ESP32-C3 Target Pods + 1-Tap Wireless Pairing
//   - Persistent Settings & High Score in ESP32-S3 NVS Flash
// ============================================================================

#include <Arduino.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#include "BatakProtocol.h"
#include "PwaAssets.h"
#include "WebDashboard.h"

// ---------------------- MASTER CONFIGURATION --------------------------------
#define AP_SSID "BATAK-Master"
#define AP_PASS "batak1234"
#define POD_ONLINE_TIMEOUT_MS 3800
#define ACTIVATE_ACK_RETRY_MS 22
#define PAIR_ARM_TIMEOUT_MS 25000
#define MAX_SSE_CLIENTS 4
#define MAX_UNASSIGNED_PODS 10

// Optional onboard addressable RGB status LED on ESP32-S3 DevKit (48 or 38)
#ifndef RGB_BUILTIN
#define MASTER_RGB_PIN 48
#else
#define MASTER_RGB_PIN RGB_BUILTIN
#endif

// ---------------------- DATA STRUCTURES -------------------------------------
enum MasterGameState : uint8_t {
  GAME_LOBBY = 0,
  GAME_COUNTDOWN = 1,
  GAME_RUNNING = 2,
  GAME_OVER = 3
};

struct PodSlot {
  bool paired;
  uint8_t mac[6];
  uint32_t lastSeenMs;
  uint32_t lastEventMs;
  uint8_t recentEvent; // 0=none, 1=hit(green), 2=wrong/miss(red)
  uint16_t lastReactionMs;
};

struct UnassignedPod {
  bool used;
  uint8_t mac[6];
  uint32_t lastSeenMs;
};

// ---------------------- GLOBALS ---------------------------------------------
WebServer httpServer(80);
WiFiClient sseClients[MAX_SSE_CLIENTS];
Preferences prefs;

PodSlot pods[BATAK_MAX_PODS]; // Index 0..9 -> Pod #1..#10
UnassignedPod unassignedPods[MAX_UNASSIGNED_PODS];
uint16_t txSeq = 0;

// Persistent Game & Visual Settings
uint16_t cfgGameDurationSec = 60;
uint16_t cfgTargetTimeoutMs = 1500;
uint8_t cfgActiveR = 255; // Default Bright Yellow / Amber
uint8_t cfgActiveG = 180;
uint8_t cfgActiveB = 0;
uint8_t cfgBrightness = 205;
uint8_t cfgFlags = 0;
uint32_t highScore = 0;

// Live Game Runtime State
MasterGameState gameState = GAME_LOBBY;
uint32_t gameStartMs = 0;
uint32_t countdownStepMs = 0;
uint8_t countdownVal = 3;

uint8_t activePodId = 0; // 1..10 when a target is lit
uint8_t prevActivePodId = 0;
uint16_t currentRoundId = 0;
uint32_t targetActivatedMs = 0;
bool targetAcked = false;
uint32_t lastActivateRetryMs = 0;
uint8_t activateRetries = 0;

// Score & Telemetry
uint32_t score = 0;
uint16_t hitsCount = 0;
uint16_t wrongCount = 0;
uint16_t timeoutCount = 0;
uint16_t currentStreak = 0;
uint16_t maxStreak = 0;
uint32_t lastReactionMs = 0;
uint32_t bestReactionMs = 0;
uint64_t totalReactionSumMs = 0;

// Pairing mode
uint8_t armedPairPodId = 0; // 1..10 when waiting for physical button tap
uint32_t armedPairStartMs = 0;

// Timers
uint32_t lastMasterPingMs = 0;
uint32_t lastSseTickMs = 0;
bool sseNeedsImmediatePush = false;

// Lock-free ESP-NOW receive ring buffer
struct MasterRxItem {
  volatile bool valid;
  uint8_t srcMac[6];
  BatakPacket pkt;
};
#define MASTER_RX_QUEUE_SIZE 24
MasterRxItem rxQueue[MASTER_RX_QUEUE_SIZE];
volatile uint8_t rxHead = 0;
volatile uint8_t rxTail = 0;

// ---------------------- UTILITY HELPERS -------------------------------------
void formatMac(const uint8_t *mac, char *out, size_t outLen) {
  snprintf(out, outLen, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2],
           mac[3], mac[4], mac[5]);
}

bool parseMac(const String &s, uint8_t out[6]) {
  unsigned int b[6];
  if (sscanf(s.c_str(), "%02x:%02x:%02x:%02x:%02x:%02x", &b[0], &b[1], &b[2],
             &b[3], &b[4], &b[5]) != 6) {
    return false;
  }
  for (int i = 0; i < 6; i++)
    out[i] = (uint8_t)b[i];
  return true;
}

bool isPodOnline(uint8_t id1Based, uint32_t now) {
  if (id1Based < 1 || id1Based > BATAK_MAX_PODS)
    return false;
  const PodSlot &p = pods[id1Based - 1];
  return p.paired && (p.lastSeenMs > 0) &&
         (now - p.lastSeenMs <= POD_ONLINE_TIMEOUT_MS);
}

void setMasterStatusLed(uint8_t r, uint8_t g, uint8_t b) {
  neopixelWrite(MASTER_RGB_PIN, r, g, b);
}

// ---------------------- NVS STORAGE -----------------------------------------
void loadAllPreferences() {
  prefs.begin("batak_mst", true);
  cfgGameDurationSec = prefs.getUShort("game_sec", 60);
  cfgTargetTimeoutMs = prefs.getUShort("timeout_ms", 1500);
  cfgActiveR = prefs.getUChar("act_r", 255);
  cfgActiveG = prefs.getUChar("act_g", 180);
  cfgActiveB = prefs.getUChar("act_b", 0);
  cfgBrightness = prefs.getUChar("brt", 205);
  cfgFlags = prefs.getUChar("flags", 0);
  highScore = prefs.getULong("hi_score", 0);

  for (uint8_t i = 0; i < BATAK_MAX_PODS; i++) {
    char key[12];
    snprintf(key, sizeof(key), "pod_mac_%u", i + 1);
    if (prefs.getBytesLength(key) == 6) {
      prefs.getBytes(key, pods[i].mac, 6);
      pods[i].paired = true;
    } else {
      pods[i].paired = false;
      memset(pods[i].mac, 0, 6);
    }
    pods[i].lastSeenMs = 0;
    pods[i].recentEvent = 0;
    pods[i].lastReactionMs = 0;
  }
  prefs.end();
}

void saveSettingsPreferences() {
  prefs.begin("batak_mst", false);
  prefs.putUShort("game_sec", cfgGameDurationSec);
  prefs.putUShort("timeout_ms", cfgTargetTimeoutMs);
  prefs.putUChar("act_r", cfgActiveR);
  prefs.putUChar("act_g", cfgActiveG);
  prefs.putUChar("act_b", cfgActiveB);
  prefs.putUChar("brt", cfgBrightness);
  prefs.putUChar("flags", cfgFlags);
  prefs.end();
}

void savePodSlotMac(uint8_t id1Based, const uint8_t mac[6]) {
  if (id1Based < 1 || id1Based > BATAK_MAX_PODS)
    return;
  prefs.begin("batak_mst", false);
  // Remove this MAC from any previous slot so two slots never share one
  // physical pod
  for (uint8_t i = 0; i < BATAK_MAX_PODS; i++) {
    if (i != (id1Based - 1) && pods[i].paired &&
        batakMacEquals(pods[i].mac, mac)) {
      pods[i].paired = false;
      memset(pods[i].mac, 0, 6);
      char oldKey[12];
      snprintf(oldKey, sizeof(oldKey), "pod_mac_%u", i + 1);
      prefs.remove(oldKey);
    }
  }
  memcpy(pods[id1Based - 1].mac, mac, 6);
  pods[id1Based - 1].paired = true;
  pods[id1Based - 1].lastSeenMs = millis();

  char key[12];
  snprintf(key, sizeof(key), "pod_mac_%u", id1Based);
  prefs.putBytes(key, mac, 6);
  prefs.end();

  // Remove from unassigned list if present
  for (int u = 0; u < MAX_UNASSIGNED_PODS; u++) {
    if (unassignedPods[u].used && batakMacEquals(unassignedPods[u].mac, mac)) {
      unassignedPods[u].used = false;
    }
  }
}

// ---------------------- ESP-NOW TRANSPORT -----------------------------------
void ensurePeer(const uint8_t *mac) {
  if (esp_now_is_peer_exist(mac))
    return;
  esp_now_peer_info_t peer;
  memset(&peer, 0, sizeof(peer));
  memcpy(peer.peer_addr, mac, 6);
  peer.channel = BATAK_WIFI_CHANNEL;
  peer.encrypt = false;
  peer.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&peer);
}

void fillConfigFields(BatakPacket &pkt) {
  pkt.r = cfgActiveR;
  pkt.g = cfgActiveG;
  pkt.b = cfgActiveB;
  pkt.brightness = cfgBrightness;
  pkt.flags = cfgFlags;
}

void sendBroadcast(BatakMsgType type, uint8_t targetPod = BATAK_POD_ALL,
                   uint16_t roundId = 0, uint32_t param32 = 0,
                   uint8_t extra = 0) {
  BatakPacket pkt;
  memset(&pkt, 0, sizeof(pkt));
  pkt.msgType = (uint8_t)type;
  pkt.podId = targetPod;
  pkt.seq = ++txSeq;
  pkt.roundId = roundId;
  pkt.param32 = param32;
  pkt.extra = extra;
  fillConfigFields(pkt);
  batakFinalizePacket(pkt);

  const uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  ensurePeer(bcast);
  esp_now_send(bcast, reinterpret_cast<const uint8_t *>(&pkt), sizeof(pkt));
}

void sendToPod(uint8_t id1Based, BatakMsgType type, uint16_t roundId = 0,
               uint32_t param32 = 0, uint8_t extra = 0) {
  if (id1Based < 1 || id1Based > BATAK_MAX_PODS)
    return;
  BatakPacket pkt;
  memset(&pkt, 0, sizeof(pkt));
  pkt.msgType = (uint8_t)type;
  pkt.podId = id1Based;
  pkt.seq = ++txSeq;
  pkt.roundId = roundId;
  pkt.param32 = param32;
  pkt.extra = extra;
  fillConfigFields(pkt);
  batakFinalizePacket(pkt);

  if (pods[id1Based - 1].paired) {
    ensurePeer(pods[id1Based - 1].mac);
    esp_now_send(pods[id1Based - 1].mac,
                 reinterpret_cast<const uint8_t *>(&pkt), sizeof(pkt));
  } else {
    const uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    esp_now_send(bcast, reinterpret_cast<const uint8_t *>(&pkt), sizeof(pkt));
  }
}

void sendMacTargeted(const uint8_t targetMac[6], BatakMsgType type,
                     uint8_t extra = 0) {
  BatakPacket pkt;
  memset(&pkt, 0, sizeof(pkt));
  pkt.msgType = (uint8_t)type;
  pkt.podId = 0;
  pkt.seq = ++txSeq;
  pkt.extra = extra;
  fillConfigFields(pkt);
  pkt.flags |= BATAK_FLAG_USE_TARGET_MAC;
  memcpy(pkt.targetMac, targetMac, 6);
  batakFinalizePacket(pkt);

  ensurePeer(targetMac);
  esp_now_send(targetMac, reinterpret_cast<const uint8_t *>(&pkt), sizeof(pkt));
  // Also send once via broadcast in case peer table is full
  const uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  esp_now_send(bcast, reinterpret_cast<const uint8_t *>(&pkt), sizeof(pkt));
}

#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
void onMasterEspNowRecv(const esp_now_recv_info_t *info, const uint8_t *data,
                        int len) {
  const uint8_t *srcMac = info->src_addr;
#else
void onMasterEspNowRecv(const uint8_t *srcMac, const uint8_t *data, int len) {
#endif
  BatakPacket incoming;
  if (!batakValidatePacket(data, len, incoming))
    return;
  if (incoming.msgType < 0x80)
    return; // Only accept Pod -> Master messages

  uint8_t nextHead = (uint8_t)((rxHead + 1) % MASTER_RX_QUEUE_SIZE);
  if (nextHead != rxTail) {
    memcpy((void *)rxQueue[rxHead].srcMac, srcMac, 6);
    memcpy((void *)&rxQueue[rxHead].pkt, &incoming, sizeof(BatakPacket));
    rxQueue[rxHead].valid = true;
    rxHead = nextHead;
  }
}

// ---------------------- GAME ENGINE -----------------------------------------
uint8_t pickNextRandomOnlinePod(uint32_t now) {
  uint8_t candidates[BATAK_MAX_PODS];
  uint8_t count = 0;

  for (uint8_t id = 1; id <= BATAK_MAX_PODS; id++) {
    if (isPodOnline(id, now) && id != prevActivePodId) {
      candidates[count++] = id;
    }
  }
  // If only 1 pod is online (same as prevActivePodId), allow selecting it again
  if (count == 0) {
    for (uint8_t id = 1; id <= BATAK_MAX_PODS; id++) {
      if (isPodOnline(id, now)) {
        candidates[count++] = id;
      }
    }
  }
  if (count == 0)
    return 0;
  return candidates[esp_random() % count];
}

void activateNextTarget(uint32_t now) {
  uint8_t nextPod = pickNextRandomOnlinePod(now);
  if (nextPod == 0) {
    activePodId = 0;
    return;
  }

  activePodId = nextPod;
  prevActivePodId = nextPod;
  currentRoundId = (currentRoundId + 1 == 0) ? 1 : (currentRoundId + 1);
  targetActivatedMs = now;
  targetAcked = false;
  lastActivateRetryMs = now;
  activateRetries = 0;

  // Broadcast MSG_ACTIVATE so target pod activates immediately AND all other
  // pods confirm Idle Blue
  sendBroadcast(MSG_ACTIVATE, activePodId, currentRoundId, cfgTargetTimeoutMs,
                0);
  sendToPod(activePodId, MSG_ACTIVATE, currentRoundId, cfgTargetTimeoutMs, 0);
  sseNeedsImmediatePush = true;
}

void startNewGame() {
  uint32_t now = millis();
  score = 0;
  hitsCount = 0;
  wrongCount = 0;
  timeoutCount = 0;
  currentStreak = 0;
  maxStreak = 0;
  lastReactionMs = 0;
  bestReactionMs = 0;
  totalReactionSumMs = 0;
  activePodId = 0;
  prevActivePodId = 0;
  armedPairPodId = 0;

  for (int i = 0; i < BATAK_MAX_PODS; i++) {
    pods[i].recentEvent = 0;
  }

  gameState = GAME_COUNTDOWN;
  countdownVal = 3;
  countdownStepMs = now;
  sendBroadcast(MSG_COUNTDOWN, BATAK_POD_ALL, 0, 0, countdownVal);
  setMasterStatusLed(40, 25, 0);
  sseNeedsImmediatePush = true;
  Serial.println("[GAME] Starting 3-2-1 countdown...");
}

void finishGame(bool aborted) {
  activePodId = 0;
  if (aborted) {
    gameState = GAME_LOBBY;
    sendBroadcast(MSG_GAME_LOBBY);
    setMasterStatusLed(0, 0, 35);
    Serial.println("[GAME] Stopped -> Lobby");
  } else {
    gameState = GAME_OVER;
    if (score > highScore) {
      highScore = score;
      prefs.begin("batak_mst", false);
      prefs.putULong("hi_score", highScore);
      prefs.end();
    }
    sendBroadcast(MSG_GAME_OVER);
    setMasterStatusLed(0, 45, 20);
    Serial.printf(
        "[GAME] Finished! Score: %lu | Hits: %u | Wrong: %u | Timeouts: %u\n",
        (unsigned long)score, hitsCount, wrongCount, timeoutCount);
  }
  sseNeedsImmediatePush = true;
}

void trackPodPresence(const uint8_t *srcMac, uint8_t reportedPodId,
                      uint32_t now) {
  if (reportedPodId >= 1 && reportedPodId <= BATAK_MAX_PODS) {
    PodSlot &slot = pods[reportedPodId - 1];
    if (!slot.paired || !batakMacEquals(slot.mac, srcMac)) {
      // Auto-sync slot MAC if pod already holds a valid saved ID and slot is
      // empty/matching
      savePodSlotMac(reportedPodId, srcMac);
    }
    slot.lastSeenMs = now;
    return;
  }

  // Check if MAC is already paired to a slot in Master NVS (re-push its ID
  // automatically!)
  for (uint8_t i = 0; i < BATAK_MAX_PODS; i++) {
    if (pods[i].paired && batakMacEquals(pods[i].mac, srcMac)) {
      pods[i].lastSeenMs = now;
      sendMacTargeted(srcMac, MSG_ASSIGN_ID, i + 1);
      return;
    }
  }

  // Otherwise track in unassigned discovery list (ID = 0)
  int freeIdx = -1;
  for (int u = 0; u < MAX_UNASSIGNED_PODS; u++) {
    if (unassignedPods[u].used &&
        batakMacEquals(unassignedPods[u].mac, srcMac)) {
      unassignedPods[u].lastSeenMs = now;
      return;
    }
    if (!unassignedPods[u].used && freeIdx < 0)
      freeIdx = u;
  }
  if (freeIdx >= 0) {
    unassignedPods[freeIdx].used = true;
    memcpy(unassignedPods[freeIdx].mac, srcMac, 6);
    unassignedPods[freeIdx].lastSeenMs = now;
    sseNeedsImmediatePush = true;
  }
}

void handlePodPacket(const uint8_t *srcMac, const BatakPacket &pkt) {
  uint32_t now = millis();
  trackPodPresence(srcMac, pkt.podId, now);

  // If 1-Tap Pairing is armed and a pod's physical button is pressed -> Pair
  // immediately!
  if (armedPairPodId >= 1 && armedPairPodId <= BATAK_MAX_PODS &&
      (pkt.msgType == MSG_PAIR_TAP ||
       (pkt.msgType == MSG_HEARTBEAT && pkt.extra == 1))) {
    uint8_t newId = armedPairPodId;
    armedPairPodId = 0;
    savePodSlotMac(newId, srcMac);
    sendMacTargeted(srcMac, MSG_ASSIGN_ID, newId);
    sseNeedsImmediatePush = true;
    char macStr[20];
    formatMac(srcMac, macStr, sizeof(macStr));
    Serial.printf("[PAIR] Paired Pod #%u -> %s\n", newId, macStr);
    return;
  }

  switch (pkt.msgType) {
  case MSG_ACK_ACTIVATE:
    if (gameState == GAME_RUNNING && pkt.podId == activePodId &&
        pkt.roundId == currentRoundId) {
      targetAcked = true;
    }
    break;

  case MSG_HIT:
    if (gameState == GAME_RUNNING && pkt.podId == activePodId &&
        pkt.roundId == currentRoundId) {
      uint32_t rt = pkt.param32;
      if (rt == 0 || rt > cfgTargetTimeoutMs + 100) {
        rt = now - targetActivatedMs;
      }
      score++;
      hitsCount++;
      currentStreak++;
      if (currentStreak > maxStreak)
        maxStreak = currentStreak;

      lastReactionMs = rt;
      totalReactionSumMs += rt;
      if (bestReactionMs == 0 || rt < bestReactionMs) {
        bestReactionMs = rt;
      }

      PodSlot &slot = pods[pkt.podId - 1];
      slot.recentEvent = 1;
      slot.lastEventMs = now;
      slot.lastReactionMs = (uint16_t)rt;

      Serial.printf("[HIT] Pod #%u in %lu ms | Score: %lu\n", pkt.podId,
                    (unsigned long)rt, (unsigned long)score);

      // Immediately light the next random target!
      activateNextTarget(now);
    }
    break;

  case MSG_WRONG_PRESS:
    if (gameState == GAME_RUNNING && pkt.podId >= 1 &&
        pkt.podId <= BATAK_MAX_PODS) {
      // Zero point deduction; active target stays lit uninterrupted!
      wrongCount++;
      currentStreak = 0;
      PodSlot &slot = pods[pkt.podId - 1];
      slot.recentEvent = 2;
      slot.lastEventMs = now;
      sseNeedsImmediatePush = true;
      Serial.printf("[WRONG] Idle Pod #%u pressed (0 pt penalty)\n", pkt.podId);
    }
    break;

  case MSG_TIMEOUT_DONE:
    if (gameState == GAME_RUNNING && pkt.podId == activePodId &&
        pkt.roundId == currentRoundId) {
      timeoutCount++;
      currentStreak = 0;
      PodSlot &slot = pods[pkt.podId - 1];
      slot.recentEvent = 2;
      slot.lastEventMs = now;
      Serial.printf("[TIMEOUT] Pod #%u expired\n", pkt.podId);
      activateNextTarget(now);
    }
    break;

  default:
    break;
  }
}

void updateGameEngine(uint32_t now) {
  // Expire 1-Tap Pairing mode after 25s
  if (armedPairPodId != 0 && (now - armedPairStartMs >= PAIR_ARM_TIMEOUT_MS)) {
    armedPairPodId = 0;
    sseNeedsImmediatePush = true;
  }

  // Clear transient Green/Red UI badges on pod cards after 500ms
  for (int i = 0; i < BATAK_MAX_PODS; i++) {
    if (pods[i].recentEvent != 0 && (now - pods[i].lastEventMs >= 500)) {
      pods[i].recentEvent = 0;
    }
  }

  // Expire stale unassigned pods
  for (int u = 0; u < MAX_UNASSIGNED_PODS; u++) {
    if (unassignedPods[u].used && (now - unassignedPods[u].lastSeenMs > 8000)) {
      unassignedPods[u].used = false;
    }
  }

  if (gameState == GAME_COUNTDOWN) {
    if (now - countdownStepMs >= 800) {
      countdownStepMs = now;
      if (countdownVal > 1) {
        countdownVal--;
        sendBroadcast(MSG_COUNTDOWN, BATAK_POD_ALL, 0, 0, countdownVal);
        sseNeedsImmediatePush = true;
      } else {
        // GO! Transition all pods to Solid Blue Idle and immediately light
        // target #1
        countdownVal = 0;
        gameState = GAME_RUNNING;
        gameStartMs = now;
        sendBroadcast(MSG_GAME_IDLE);
        setMasterStatusLed(0, 50, 0);
        activateNextTarget(now);
      }
    }
  } else if (gameState == GAME_RUNNING) {
    uint32_t gameDurationMs = (uint32_t)cfgGameDurationSec * 1000UL;
    if (now - gameStartMs >= gameDurationMs) {
      finishGame(false);
      return;
    }

    if (activePodId == 0) {
      // Waiting for at least 1 online pod
      if (now - lastActivateRetryMs >= 250) {
        lastActivateRetryMs = now;
        activateNextTarget(now);
      }
    } else {
      // Fast retry if pod hasn't ACKed MSG_ACTIVATE yet
      if (!targetAcked && activateRetries < 4 &&
          (now - lastActivateRetryMs >= ACTIVATE_ACK_RETRY_MS)) {
        lastActivateRetryMs = now;
        activateRetries++;
        sendToPod(activePodId, MSG_ACTIVATE, currentRoundId, cfgTargetTimeoutMs,
                  0);
      }

      // Master watchdog timeout (+35ms grace for last-millisecond wireless HIT
      // packet)
      if (now - targetActivatedMs >= (uint32_t)cfgTargetTimeoutMs + 35UL) {
        uint8_t timedOutPod = activePodId;
        timeoutCount++;
        currentStreak = 0;
        pods[timedOutPod - 1].recentEvent = 2;
        pods[timedOutPod - 1].lastEventMs = now;
        sendToPod(timedOutPod, MSG_DEACTIVATE, currentRoundId, 0, 1);
        activateNextTarget(now);
      }
    }
  }
}

// ---------------------- JSON & SSE WEB SERVER -------------------------------
String buildStateJson() {
  uint32_t now = millis();
  uint32_t remMs = 0;
  if (gameState == GAME_RUNNING) {
    uint32_t totalMs = (uint32_t)cfgGameDurationSec * 1000UL;
    uint32_t elapsed = now - gameStartMs;
    remMs = (elapsed < totalMs) ? (totalMs - elapsed) : 0;
  } else if (gameState == GAME_LOBBY || gameState == GAME_COUNTDOWN) {
    remMs = (uint32_t)cfgGameDurationSec * 1000UL;
  }

  uint32_t avgRt =
      (hitsCount > 0) ? (uint32_t)(totalReactionSumMs / hitsCount) : 0;

  String j;
  j.reserve(1400);
  j += "{\"state\":";
  j += (uint8_t)gameState;
  j += ",\"cd\":";
  j += countdownVal;
  j += ",\"score\":";
  j += score;
  j += ",\"hi\":";
  j += highScore;
  j += ",\"remMs\":";
  j += remMs;
  j += ",\"hits\":";
  j += hitsCount;
  j += ",\"wrong\":";
  j += wrongCount;
  j += ",\"miss\":";
  j += timeoutCount;
  j += ",\"streak\":";
  j += currentStreak;
  j += ",\"maxStreak\":";
  j += maxStreak;
  j += ",\"lastRt\":";
  j += lastReactionMs;
  j += ",\"avgRt\":";
  j += avgRt;
  j += ",\"bestRt\":";
  j += bestReactionMs;
  j += ",\"activePod\":";
  j += activePodId;
  j += ",\"pairPod\":";
  j += armedPairPodId;
  j += ",\"cfgSec\":";
  j += cfgGameDurationSec;
  j += ",\"cfgMs\":";
  j += cfgTargetTimeoutMs;
  j += ",\"cfgR\":";
  j += cfgActiveR;
  j += ",\"cfgG\":";
  j += cfgActiveG;
  j += ",\"cfgB\":";
  j += cfgActiveB;
  j += ",\"cfgBrt\":";
  j += cfgBrightness;
  j += ",\"cfgFlags\":";
  j += cfgFlags;

  j += ",\"pods\":[";
  for (uint8_t i = 0; i < BATAK_MAX_PODS; i++) {
    if (i > 0)
      j += ",";
    char macStr[20];
    formatMac(pods[i].mac, macStr, sizeof(macStr));
    bool on = isPodOnline(i + 1, now);
    j += "{\"paired\":";
    j += (pods[i].paired ? "true" : "false");
    j += ",\"on\":";
    j += (on ? "true" : "false");
    j += ",\"mac\":\"";
    j += macStr;
    j += "\"";
    j += ",\"ev\":";
    j += pods[i].recentEvent;
    j += ",\"rt\":";
    j += pods[i].lastReactionMs;
    j += "}";
  }
  j += "],\"unassigned\":[";
  bool firstU = true;
  for (int u = 0; u < MAX_UNASSIGNED_PODS; u++) {
    if (unassignedPods[u].used &&
        (now - unassignedPods[u].lastSeenMs <= 8000)) {
      if (!firstU)
        j += ",";
      firstU = false;
      char macStr[20];
      formatMac(unassignedPods[u].mac, macStr, sizeof(macStr));
      j += "\"";
      j += macStr;
      j += "\"";
    }
  }
  j += "]}";
  return j;
}

void pushSseUpdate() {
  bool anyConnected = false;
  for (int i = 0; i < MAX_SSE_CLIENTS; i++) {
    if (sseClients[i] && sseClients[i].connected()) {
      anyConnected = true;
      break;
    }
  }
  if (!anyConnected)
    return;

  String payload = "data: " + buildStateJson() + "\n\n";
  for (int i = 0; i < MAX_SSE_CLIENTS; i++) {
    if (sseClients[i] && sseClients[i].connected()) {
      sseClients[i].print(payload);
    }
  }
}

void setupWebRoutes() {
  httpServer.on("/", HTTP_GET,
                []() { httpServer.send_P(200, "text/html", SCORE_PAGE_HTML); });

  httpServer.on("/score", HTTP_GET,
                []() { httpServer.send_P(200, "text/html", SCORE_PAGE_HTML); });

  httpServer.on("/admin", HTTP_GET,
                []() { httpServer.send_P(200, "text/html", ADMIN_PAGE_HTML); });

  // PWA Manifest, App Icons (PNG for iPad/iOS & SVG), and Service Worker
  httpServer.on("/manifest.json", HTTP_GET, []() {
    httpServer.sendHeader("Cache-Control", "public, max-age=86400");
    httpServer.send_P(200, "application/manifest+json", PWA_MANIFEST_SCORE);
  });

  httpServer.on("/admin-manifest.json", HTTP_GET, []() {
    httpServer.sendHeader("Cache-Control", "public, max-age=86400");
    httpServer.send_P(200, "application/manifest+json", PWA_MANIFEST_ADMIN);
  });

  httpServer.on("/sw.js", HTTP_GET, []() {
    httpServer.sendHeader("Cache-Control", "no-cache");
    httpServer.send_P(200, "application/javascript", PWA_SW_JS);
  });

  httpServer.on("/icon.svg", HTTP_GET, []() {
    httpServer.sendHeader("Cache-Control", "public, max-age=86400");
    httpServer.send_P(200, "image/svg+xml", PWA_ICON_SVG);
  });

  auto sendPngIcon = []() {
    httpServer.sendHeader("Cache-Control", "public, max-age=86400");
    httpServer.send_P(200, "image/png",
                      reinterpret_cast<const char *>(PWA_ICON_PNG),
                      PWA_ICON_PNG_LEN);
  };
  httpServer.on("/icon-192.png", HTTP_GET, sendPngIcon);
  httpServer.on("/apple-touch-icon.png", HTTP_GET, sendPngIcon);

  httpServer.on("/api/state", HTTP_GET, []() {
    httpServer.send(200, "application/json", buildStateJson());
  });

  httpServer.on("/events", HTTP_GET, []() {
    WiFiClient c = httpServer.client();
    c.setNoDelay(true);
    c.print("HTTP/1.1 200 OK\r\n"
            "Content-Type: text/event-stream\r\n"
            "Cache-Control: no-cache\r\n"
            "Connection: keep-alive\r\n"
            "Access-Control-Allow-Origin: *\r\n\r\n");
    c.print("data: " + buildStateJson() + "\n\n");

    int slot = 0;
    for (int i = 0; i < MAX_SSE_CLIENTS; i++) {
      if (!sseClients[i] || !sseClients[i].connected()) {
        slot = i;
        break;
      }
    }
    if (sseClients[slot] && sseClients[slot].connected()) {
      sseClients[slot].stop();
    }
    sseClients[slot] = c;
  });

  httpServer.on("/api/cmd", HTTP_ANY, []() {
    String action = httpServer.arg("action");

    if (action == "start") {
      startNewGame();
    } else if (action == "stop") {
      finishGame(true);
    } else if (action == "reset_hi") {
      highScore = 0;
      prefs.begin("batak_mst", false);
      prefs.putULong("hi_score", 0);
      prefs.end();
      sseNeedsImmediatePush = true;
    } else if (action == "settings") {
      int sec = httpServer.arg("sec").toInt();
      int ms = httpServer.arg("ms").toInt();
      if (sec >= 10 && sec <= 600)
        cfgGameDurationSec = (uint16_t)sec;
      if (ms >= 250 && ms <= 5000)
        cfgTargetTimeoutMs = (uint16_t)ms;
      if (httpServer.hasArg("r"))
        cfgActiveR = (uint8_t)constrain(httpServer.arg("r").toInt(), 0, 255);
      if (httpServer.hasArg("g"))
        cfgActiveG = (uint8_t)constrain(httpServer.arg("g").toInt(), 0, 255);
      if (httpServer.hasArg("b"))
        cfgActiveB = (uint8_t)constrain(httpServer.arg("b").toInt(), 0, 255);
      if (httpServer.hasArg("brt"))
        cfgBrightness =
            (uint8_t)constrain(httpServer.arg("brt").toInt(), 25, 255);

      uint8_t f = 0;
      if (httpServer.arg("rev").toInt() == 1)
        f |= BATAK_FLAG_REVERSE_STRIP;
      if (httpServer.arg("keepBlue").toInt() == 1)
        f |= BATAK_FLAG_KEEP_BTN_BLUE;
      cfgFlags = f;

      saveSettingsPreferences();
      sendBroadcast(MSG_CONFIG);
      sseNeedsImmediatePush = true;
    } else if (action == "test_pod") {
      uint8_t id = (uint8_t)httpServer.arg("id").toInt();
      if (id >= 1 && id <= BATAK_MAX_PODS) {
        sendToPod(id, MSG_TEST_POD);
      }
    } else if (action == "test_all") {
      sendBroadcast(MSG_TEST_POD, BATAK_POD_ALL);
    } else if (action == "arm_pair") {
      uint8_t id = (uint8_t)httpServer.arg("id").toInt();
      if (id >= 1 && id <= BATAK_MAX_PODS && gameState != GAME_RUNNING) {
        armedPairPodId = id;
        armedPairStartMs = millis();
        sseNeedsImmediatePush = true;
      }
    } else if (action == "cancel_pair") {
      armedPairPodId = 0;
      sseNeedsImmediatePush = true;
    } else if (action == "blink_mac") {
      uint8_t mac[6];
      if (parseMac(httpServer.arg("mac"), mac)) {
        sendMacTargeted(mac, MSG_TEST_POD, 0);
      }
    } else if (action == "assign_mac") {
      uint8_t mac[6];
      uint8_t id = (uint8_t)httpServer.arg("id").toInt();
      if (id >= 1 && id <= BATAK_MAX_PODS &&
          parseMac(httpServer.arg("mac"), mac)) {
        savePodSlotMac(id, mac);
        sendMacTargeted(mac, MSG_ASSIGN_ID, id);
        sseNeedsImmediatePush = true;
      }
    }

    httpServer.send(200, "application/json", buildStateJson());
  });
}

// ---------------------- SERIAL CONSOLE HELPER -------------------------------
void pollSerialCommands() {
  if (!Serial.available())
    return;
  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  if (cmd.equalsIgnoreCase("start")) {
    startNewGame();
  } else if (cmd.equalsIgnoreCase("stop")) {
    finishGame(true);
  } else if (cmd.startsWith("pair ")) {
    int id = cmd.substring(5).toInt();
    if (id >= 1 && id <= BATAK_MAX_PODS) {
      armedPairPodId = (uint8_t)id;
      armedPairStartMs = millis();
      Serial.printf(
          "[PAIR] Armed for Pod #%d - press physical pod button now!\n", id);
    }
  } else if (cmd.equalsIgnoreCase("status")) {
    Serial.println(buildStateJson());
  }
}

// ---------------------- ARDUINO SETUP & LOOP --------------------------------
void setup() {
  Serial.begin(115200);
  setMasterStatusLed(0, 0, 35);

  loadAllPreferences();

  // Start SoftAP + STA locked strictly to Channel 1 with zero Wi-Fi sleep
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);
  esp_wifi_set_ps(WIFI_PS_NONE);
  WiFi.softAP(AP_SSID, AP_PASS, BATAK_WIFI_CHANNEL, 0, 4);
  delay(100);

  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(BATAK_WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);

  if (esp_now_init() != ESP_OK) {
    Serial.println("[ERR] Master ESP-NOW init failed! Rebooting...");
    delay(1000);
    ESP.restart();
  }
  esp_now_register_recv_cb(onMasterEspNowRecv);

  // Pre-register broadcast + any saved paired pod MACs
  const uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  ensurePeer(bcast);
  for (uint8_t i = 0; i < BATAK_MAX_PODS; i++) {
    if (pods[i].paired)
      ensurePeer(pods[i].mac);
  }

  setupWebRoutes();
  httpServer.begin();

  sendBroadcast(MSG_GAME_LOBBY);

  uint8_t staMac[6];
  esp_wifi_get_mac(WIFI_IF_STA, staMac);
  Serial.println("\n================================================");
  Serial.println("  BATAK MASTER CONTROLLER (ESP32-S3) READY");
  Serial.printf("  Wi-Fi AP : %s  (Password: %s)\n", AP_SSID, AP_PASS);
  Serial.printf("  Score UI : http://%s/\n",
                WiFi.softAPIP().toString().c_str());
  Serial.printf("  Admin UI : http://%s/admin\n",
                WiFi.softAPIP().toString().c_str());
  Serial.printf("  ESP-NOW  : %02X:%02X:%02X:%02X:%02X:%02X (Channel %d)\n",
                staMac[0], staMac[1], staMac[2], staMac[3], staMac[4],
                staMac[5], BATAK_WIFI_CHANNEL);
  Serial.println("================================================");
}

void loop() {
  // 1. Process incoming ESP-NOW packets from all 10 pods
  while (rxTail != rxHead) {
    if (rxQueue[rxTail].valid) {
      uint8_t src[6];
      BatakPacket pkt;
      memcpy(src, (const void *)rxQueue[rxTail].srcMac, 6);
      memcpy(&pkt, (const void *)&rxQueue[rxTail].pkt, sizeof(BatakPacket));
      rxQueue[rxTail].valid = false;
      rxTail = (uint8_t)((rxTail + 1) % MASTER_RX_QUEUE_SIZE);
      handlePodPacket(src, pkt);
    } else {
      rxTail = (uint8_t)((rxTail + 1) % MASTER_RX_QUEUE_SIZE);
    }
  }

  uint32_t now = millis();

  // 2. Advance BATAK game state machine
  updateGameEngine(now);

  // 3. Serve Web Dashboard HTTP requests & Serial CLI
  httpServer.handleClient();
  pollSerialCommands();

  // 4. Broadcast periodic Master beacon so newly powered pods learn Master MAC
  // & config
  if (now - lastMasterPingMs >= 1000) {
    lastMasterPingMs = now;
    sendBroadcast(MSG_PING);
  }

  // 5. Push live SSE telemetry to connected browser dashboards
  uint32_t sseInterval =
      (gameState == GAME_RUNNING || gameState == GAME_COUNTDOWN) ? 100 : 500;
  if (sseNeedsImmediatePush || (now - lastSseTickMs >= sseInterval)) {
    sseNeedsImmediatePush = false;
    lastSseTickMs = now;
    pushSseUpdate();
  }
}
