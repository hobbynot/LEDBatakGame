#ifndef BATAK_PROTOCOL_H
#define BATAK_PROTOCOL_H

#include <Arduino.h>

// ============================================================================
// BATAK Wireless Reaction Game - Shared ESP-NOW Protocol
// Master: ESP32-S3  |  Pods (x10): ESP32-C3 SuperMini
// ============================================================================

#define BATAK_WIFI_CHANNEL   1
#define BATAK_MAX_PODS       10
#define BATAK_MAGIC          0xBA
#define BATAK_PROTO_VER      1
#define BATAK_POD_ALL        0xFF

// Flags bitmask carried in BatakPacket::flags
#define BATAK_FLAG_REVERSE_STRIP   0x01  // 0: Far end -> Button (179->0), 1: Button -> Far end (0->179)
#define BATAK_FLAG_KEEP_BTN_BLUE   0x02  // 1: Keep button Blue while active (strip-only cue)
#define BATAK_FLAG_USE_TARGET_MAC  0x04  // 1: Match packet by targetMac[6] instead of podId

enum BatakMsgType : uint8_t {
  // Master -> Pod(s)
  MSG_PING           = 0x10,  // Master beacon + config sync
  MSG_GAME_LOBBY     = 0x11,  // Calm standby breathing Blue on pods
  MSG_COUNTDOWN      = 0x12,  // extra = 3, 2, 1, 0 (GO)
  MSG_GAME_IDLE      = 0x13,  // Game running: all pods Solid Blue, strips Off
  MSG_ACTIVATE       = 0x14,  // Activate target podId for param32 (durationMs) with roundId
  MSG_DEACTIVATE     = 0x15,  // Cancel/timeout podId (extra: 0=silent idle, 1=timeout red flash)
  MSG_GAME_OVER      = 0x16,  // End of game celebration -> back to lobby
  MSG_CONFIG         = 0x17,  // Live update brightness, active color, and strip flags
  MSG_ASSIGN_ID      = 0x18,  // Set pod's permanent ID (targetMac, extra = newPodId 0..10)
  MSG_TEST_POD       = 0x19,  // Trigger test sweep on target podId or targetMac

  // Pod -> Master
  MSG_HEARTBEAT      = 0x80,  // Periodic pod status (param32 = uptimeMs, extra = btnPressed)
  MSG_ACK_ACTIVATE   = 0x81,  // Pod confirms MSG_ACTIVATE received for roundId
  MSG_HIT            = 0x82,  // Correct press in time! param32 = exact reactionMs
  MSG_WRONG_PRESS    = 0x83,  // Idle blue pod was pressed during active game
  MSG_TIMEOUT_DONE   = 0x84,  // Pod local timer expired without press for roundId
  MSG_PAIR_TAP       = 0x85   // Button tapped outside active game (used for 1-press pairing)
};

struct __attribute__((packed)) BatakPacket {
  uint8_t  magic;         // BATAK_MAGIC (0xBA)
  uint8_t  version;       // BATAK_PROTO_VER (1)
  uint8_t  msgType;       // BatakMsgType
  uint8_t  podId;         // Pod ID (1..10, 0=unassigned, 0xFF=broadcast target)
  uint16_t seq;           // Rolling packet counter
  uint16_t roundId;       // Current target activation round ID
  uint32_t param32;       // durationMs / reactionMs / uptimeMs
  uint8_t  r;             // Active target color Red
  uint8_t  g;             // Active target color Green
  uint8_t  b;             // Active target color Blue
  uint8_t  brightness;    // Master LED brightness scale (25..255)
  uint8_t  flags;         // BATAK_FLAG_* bitmask
  uint8_t  extra;         // Sub-parameter (countdown step, newPodId, timeout reason, etc.)
  uint8_t  targetMac[6];  // Target MAC for pairing/testing unassigned pods
  uint8_t  crc8;          // CRC-8 checksum over preceding bytes
};

static inline uint8_t batakCrc8(const uint8_t *data, size_t len) {
  uint8_t crc = 0x00;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t b = 0; b < 8; b++) {
      if (crc & 0x80) {
        crc = (uint8_t)((crc << 1) ^ 0x07);
      } else {
        crc <<= 1;
      }
    }
  }
  return crc;
}

static inline void batakFinalizePacket(BatakPacket &pkt) {
  pkt.magic = BATAK_MAGIC;
  pkt.version = BATAK_PROTO_VER;
  pkt.crc8 = batakCrc8(reinterpret_cast<const uint8_t *>(&pkt), sizeof(BatakPacket) - 1);
}

static inline bool batakValidatePacket(const uint8_t *raw, int len, BatakPacket &out) {
  if (len != (int)sizeof(BatakPacket)) {
    return false;
  }
  memcpy(&out, raw, sizeof(BatakPacket));
  if (out.magic != BATAK_MAGIC || out.version != BATAK_PROTO_VER) {
    return false;
  }
  uint8_t expected = batakCrc8(raw, sizeof(BatakPacket) - 1);
  return (out.crc8 == expected);
}

static inline bool batakMacEquals(const uint8_t *a, const uint8_t *b) {
  return memcmp(a, b, 6) == 0;
}

#endif // BATAK_PROTOCOL_H
