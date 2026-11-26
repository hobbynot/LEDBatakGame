// ============================================================================
// BATAK Pod Standalone Hardware Test Sketch (No Master / No Wi-Fi needed!)
// Board: ESP32-C3 SuperMini ("ESP32C3 Dev Module", CDCOnBoot=Enabled, Flash=DIO 40MHz)
//
// Connected Hardware Verified by This Sketch:
//   GPIO 3 -> Arcade Button Switch (NO terminal to GPIO 3, COM to GND)
//   GPIO 4 -> Long WS2812B Strip (120 LEDs) via Level Shifter A1 -> B1
//   GPIO 5 -> Button WS2812B Ring (10 LEDs) via Level Shifter A2 -> B2
//   GPIO 8 -> Onboard Blue Status LED (Active LOW)
//
// What It Does:
//   1. Boot Self-Test (~4 sec):
//      - Checks if button switch is accidentally wired NC (stuck LOW).
//      - Flashes RED -> GREEN -> BLUE on BOTH 10-LED button and 120-LED strip.
//      - Runs a fast 0 -> 119 sweep across all 120 strip LEDs (LED 0=Green, LED 119=Red)
//        so you can verify every single LED and check strip direction!
//   2. Interactive Solo BATAK Reaction Loop:
//      - IDLE (2.5 sec): Button glows SOLID BLUE, Strip OFF.
//          -> Press button while Blue = WRONG PRESS (flashes RED!)
//      - ACTIVE (2.0 sec): Button glows BRIGHT AMBER + Comet travels LED 119 -> LED 0!
//          -> Press button in time = CORRECT HIT (flashes GREEN + prints reaction ms!)
//          -> Let comet reach end  = TIMEOUT MISS (flashes RED!)
//
// Optional Serial Monitor Commands (115200 baud):
//   'f' -> Flip strip travel direction (119->0 vs 0->119)
//   's' -> Re-run Boot RGB + 120-LED Sweep self-test
//   'b' -> Toggle Brightness (80% <-> 50%) to check 5V 1A SMPS stability
// ============================================================================

#include <Arduino.h>
#include "Ws2812Driver.h"

// ---------------------- HARDWARE CONFIGURATION ------------------------------
#define PIN_BUTTON             3
#define PIN_STRIP_LEDS         4
#define PIN_BTN_LEDS           5
#define PIN_ONBOARD_LED        8

#define NUM_STRIP_LEDS         120    // Your long strip: 120 LEDs
#define NUM_BTN_LEDS           10     // Your button LEDs: 10 LEDs
#define MAX_POD_CURRENT_MA     820    // Safe cap for 5V 1A SMPS

#define IDLE_WAIT_MS           2500   // Wait 2.5s in Idle Blue before activating
#define ACTIVE_TRAVEL_MS       2000   // 2.0s Style A travel time (easy to test visually)
#define FEEDBACK_FLASH_MS      400    // Green / Red flash duration
#define COMET_TAIL_LEDS        18.0f
#define DEBOUNCE_MS            45

// ---------------------- STATE MACHINE ---------------------------------------
enum TestState : uint8_t {
  ST_IDLE_BLUE = 0,
  ST_ACTIVE_COMET,
  ST_FLASH_GREEN,
  ST_FLASH_RED
};

Ws2812Strip<NUM_STRIP_LEDS> stripLeds;
Ws2812Strip<NUM_BTN_LEDS>   btnLeds;

TestState state        = ST_IDLE_BLUE;
uint32_t  stateStartMs = 0;
uint32_t  lastRenderMs = 0;
uint8_t   brightness   = 205;   // ~80%
bool      reverseDir   = false; // false: LED 119 -> LED 0 (far end -> button)
float     caughtPos    = 0.0f;

bool      btnPrev      = false;
uint32_t  lastBtnMs    = 0;
uint32_t  hitCount     = 0;
uint32_t  wrongCount   = 0;
uint32_t  missCount    = 0;

// ---------------------- HELPERS ---------------------------------------------
void pushLeds() {
  showPowerLimited(stripLeds, btnLeds, brightness, MAX_POD_CURRENT_MA);
}

void drawComet(float progress, RgbColor col, bool rev) {
  stripLeds.clear();
  if (progress < 0.0f) progress = 0.0f;
  if (progress > 1.0f) progress = 1.0f;

  float headPos = rev
      ? (progress * (float)(NUM_STRIP_LEDS - 1))
      : ((1.0f - progress) * (float)(NUM_STRIP_LEDS - 1));
  float tailSign = rev ? -1.0f : 1.0f;

  for (int i = 0; i < NUM_STRIP_LEDS; i++) {
    float delta = ((float)i - headPos) * tailSign;
    float intensity = 0.0f;

    if (delta >= -1.4f && delta < 0.0f) {
      intensity = 1.0f + (delta / 1.4f);
    } else if (delta >= 0.0f && delta <= COMET_TAIL_LEDS) {
      float norm = 1.0f - (delta / COMET_TAIL_LEDS);
      intensity = norm * norm;
    }

    if (intensity > 0.005f) {
      uint8_t s = (uint8_t)(intensity * 255.0f);
      RgbColor px = scaleRgb(col, s);
      if (delta >= -0.6f && delta <= 1.2f) {
        uint8_t boost = (uint8_t)((1.0f - fabs(delta) / 1.8f) * 90.0f);
        px.r = (px.r + boost > 255) ? 255 : (px.r + boost);
        px.g = (px.g + boost > 255) ? 255 : (px.g + boost);
        px.b = (px.b + boost > 255) ? 255 : (px.b + boost);
      }
      stripLeds.setPixel(i, px);
    }
  }
}

void runBootSelfTest() {
  Serial.println("\n================ HARDWARE SELF-TEST ================");

  // 1. Check button switch wiring at rest
  if (digitalRead(PIN_BUTTON) == LOW) {
    Serial.println("[WARN] Button GPIO 3 is LOW at rest! Check if wired to NC instead of NO (or button held down).");
  } else {
    Serial.println("[OK]   Button GPIO 3 is HIGH at rest (pull-up working).");
  }

  // 2. Color Order Test: RED -> GREEN -> BLUE on BOTH Button (10) & Strip first 20 LEDs
  const char *names[3] = {"RED", "GREEN", "BLUE"};
  RgbColor cols[3]     = {makeRgb(255, 0, 0), makeRgb(0, 255, 0), makeRgb(0, 0, 255)};
  for (int c = 0; c < 3; c++) {
    Serial.printf("[TEST] Color Check: %s (10 Button LEDs + Strip LEDs 0..19)\n", names[c]);
    btnLeds.fill(cols[c]);
    stripLeds.clear();
    for (int i = 0; i < 20; i++) stripLeds.setPixel(i, cols[c]);
    pushLeds();
    delay(650);
  }

  // 3. Full 120-LED Strip Sweep (LED 0 -> LED 119)
  Serial.println("[TEST] Sweeping all 120 Strip LEDs (LED 0 -> LED 119)...");
  btnLeds.fill(makeRgb(0, 220, 255));
  for (int i = 0; i < NUM_STRIP_LEDS; i += 2) {
    stripLeds.clear();
    // Highlight LED 0 (Green) and LED 119 (Red) as endpoint markers!
    stripLeds.setPixel(0, makeRgb(0, 255, 0));
    stripLeds.setPixel(NUM_STRIP_LEDS - 1, makeRgb(255, 0, 0));
    for (int k = 0; k < 8; k++) {
      stripLeds.setPixel(i - k, scaleRgb(makeRgb(0, 220, 255), (uint8_t)(255 - k * 28)));
    }
    pushLeds();
    delay(15);
  }

  // Brief flash of endpoints (LED 0..2 = GREEN, LED 117..119 = RED)
  stripLeds.clear();
  for (int i = 0; i < 3; i++) {
    stripLeds.setPixel(i, makeRgb(0, 255, 0));
    stripLeds.setPixel(NUM_STRIP_LEDS - 1 - i, makeRgb(255, 0, 0));
  }
  pushLeds();
  Serial.println("[TEST] Endpoint check: LED 0..2 = GREEN | LED 117..119 = RED");
  delay(800);

  Serial.println("============= STARTING SOLO BATAK LOOP =============");
  Serial.println("Commands: 'f' = flip direction | 's' = re-run self-test | 'b' = brightness 80%/50%\n");

  state = ST_IDLE_BLUE;
  stateStartMs = millis();
}

void pollSerial() {
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == 'f' || ch == 'F') {
      reverseDir = !reverseDir;
      Serial.printf("[CMD] Strip direction flipped -> %s\n",
                    reverseDir ? "LED 0 -> LED 119" : "LED 119 -> LED 0 (default)");
    } else if (ch == 's' || ch == 'S') {
      runBootSelfTest();
    } else if (ch == 'b' || ch == 'B') {
      brightness = (brightness > 150) ? 128 : 205;
      Serial.printf("[CMD] Brightness set to %u%%\n", (unsigned)(brightness * 100U / 255U));
    }
  }
}

void pollButton(uint32_t now) {
  bool pressed = (digitalRead(PIN_BUTTON) == LOW);

  if (pressed && !btnPrev && (now - lastBtnMs >= DEBOUNCE_MS)) {
    btnPrev = true;
    lastBtnMs = now;

    if (state == ST_ACTIVE_COMET) {
      uint32_t rt = now - stateStartMs;
      hitCount++;
      float prog = (float)rt / (float)ACTIVE_TRAVEL_MS;
      if (prog > 1.0f) prog = 1.0f;
      caughtPos = reverseDir ? (prog * (NUM_STRIP_LEDS - 1))
                             : ((1.0f - prog) * (NUM_STRIP_LEDS - 1));

      Serial.printf("[HIT!  ] Correct press in %lu ms!  (Hits: %lu | Wrong: %lu | Miss: %lu)\n",
                    (unsigned long)rt, (unsigned long)hitCount,
                    (unsigned long)wrongCount, (unsigned long)missCount);
      state = ST_FLASH_GREEN;
      stateStartMs = now;

    } else if (state == ST_IDLE_BLUE) {
      wrongCount++;
      Serial.printf("[WRONG ] Pressed during IDLE BLUE -> Flashing RED!  (Wrong: %lu)\n",
                    (unsigned long)wrongCount);
      state = ST_FLASH_RED;
      stateStartMs = now;
    } else {
      Serial.println("[BTN   ] Pressed during flash feedback");
    }
  } else if (!pressed && btnPrev && (now - lastBtnMs >= DEBOUNCE_MS)) {
    btnPrev = false;
    lastBtnMs = now;
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_ONBOARD_LED, OUTPUT);

  // Brief 1.5s startup wait so USB Serial Monitor connects cleanly
  for (int i = 0; i < 8; i++) {
    digitalWrite(PIN_ONBOARD_LED, (i & 1) ? LOW : HIGH);
    delay(180);
  }
  digitalWrite(PIN_ONBOARD_LED, HIGH);

  Serial.println("\n=== BATAK POD HARDWARE TEST (ESP32-C3) ===");
  Serial.printf("Config: Button=GPIO %d | Strip=GPIO %d (%d LEDs) | BtnRing=GPIO %d (%d LEDs)\n",
                PIN_BUTTON, PIN_STRIP_LEDS, NUM_STRIP_LEDS, PIN_BTN_LEDS, NUM_BTN_LEDS);

  bool ok1 = stripLeds.begin(PIN_STRIP_LEDS);
  bool ok2 = btnLeds.begin(PIN_BTN_LEDS);
  Serial.printf("RMT Init -> Strip: %s | Button Ring: %s\n", ok1 ? "OK" : "FAIL", ok2 ? "OK" : "FAIL");

  runBootSelfTest();
}

void loop() {
  uint32_t now = millis();
  pollSerial();
  pollButton(now);

  if (now - lastRenderMs < 10) return; // 100 FPS
  lastRenderMs = now;

  uint32_t elapsed = now - stateStartMs;

  // State transitions
  if (state == ST_IDLE_BLUE && elapsed >= IDLE_WAIT_MS) {
    state = ST_ACTIVE_COMET;
    stateStartMs = now;
    elapsed = 0;
    Serial.println("[ACTIVE] Target LIT (Amber) -> Comet traveling down 120 LEDs! Press button now!");
  } else if (state == ST_ACTIVE_COMET && elapsed >= ACTIVE_TRAVEL_MS) {
    missCount++;
    Serial.printf("[MISS  ] Timeout (%d ms) -> Flashing RED!  (Misses: %lu)\n",
                  ACTIVE_TRAVEL_MS, (unsigned long)missCount);
    state = ST_FLASH_RED;
    stateStartMs = now;
    elapsed = 0;
  } else if ((state == ST_FLASH_GREEN || state == ST_FLASH_RED) && elapsed >= FEEDBACK_FLASH_MS) {
    state = ST_IDLE_BLUE;
    stateStartMs = now;
    elapsed = 0;
    Serial.println("[IDLE  ] Button SOLID BLUE, Strip OFF (press now to test WRONG RED flash)");
  }

  // Render LEDs
  switch (state) {
    case ST_IDLE_BLUE:
      stripLeds.clear();
      btnLeds.fill(makeRgb(0, 55, 255));
      break;

    case ST_ACTIVE_COMET: {
      float prog = (float)elapsed / (float)ACTIVE_TRAVEL_MS;
      RgbColor amber = makeRgb(255, 180, 0);
      drawComet(prog, amber, reverseDir);
      btnLeds.fill(amber);
      break;
    }

    case ST_FLASH_GREEN:
      btnLeds.fill(makeRgb(0, 255, 35));
      stripLeds.clear();
      if (elapsed < 200) {
        uint8_t fade = (uint8_t)(255U - (elapsed * 255U) / 200U);
        int c = (int)(caughtPos + 0.5f);
        int spread = (int)(elapsed / 18U);
        for (int d = -6; d <= 6; d++) {
          uint8_t amp = (uint8_t)((fade * (7 - abs(d))) / 7);
          stripLeds.addPixel(c + d + spread, makeRgb(0, amp, (uint8_t)(amp / 6)));
          stripLeds.addPixel(c + d - spread, makeRgb(0, amp, (uint8_t)(amp / 6)));
        }
      }
      break;

    case ST_FLASH_RED:
      stripLeds.clear();
      btnLeds.fill(makeRgb(255, 0, 0));
      break;
  }

  pushLeds();
  digitalWrite(PIN_ONBOARD_LED, (state == ST_ACTIVE_COMET) ? LOW : ((now % 1000 < 60) ? LOW : HIGH));
}
