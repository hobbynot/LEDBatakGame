#ifndef WS2812_DRIVER_H
#define WS2812_DRIVER_H

#include "esp32-hal-rmt.h"
#include <Arduino.h>

#if defined(CONFIG_IDF_TARGET_ESP32C3) && (!defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR < 3)
extern "C" void phy_bbpll_en_usb(bool en);
#endif

// ============================================================================
// Zero-Dependency Hardware RMT WS2812B Driver for ESP32 / ESP32-C3 / ESP32-S3
// - Uses hardware RMT peripheral (does NOT disable Wi-Fi / ESP-NOW interrupts)
// - Compatible with both ESP32 Arduino Core 2.x and 3.x
// - Built-in dual-channel real-time 5V milliamps current limiter
// ============================================================================

struct RgbColor {
  uint8_t r;
  uint8_t g;
  uint8_t b;
};

static inline RgbColor makeRgb(uint8_t r, uint8_t g, uint8_t b) {
  RgbColor c = {r, g, b};
  return c;
}

static inline RgbColor scaleRgb(RgbColor c, uint8_t scale) {
  RgbColor out;
  out.r = (uint8_t)(((uint16_t)c.r * scale) >> 8);
  out.g = (uint8_t)(((uint16_t)c.g * scale) >> 8);
  out.b = (uint8_t)(((uint16_t)c.b * scale) >> 8);
  return out;
}

template <uint16_t NUM_LEDS> class Ws2812Strip {
public:
  RgbColor pixels[NUM_LEDS];

  bool begin(uint8_t pin) {
    _pin = pin;
    clear();
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    return rmtInit(_pin, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 10000000);
#else
    _rmt = rmtInit(_pin, RMT_TX_MODE, RMT_MEM_64);
    if (!_rmt) {
      return false;
    }
    rmtSetTick(_rmt, 100.0f); // 100 ns tick (10 MHz)
    return true;
#endif
  }

  uint16_t length() const { return NUM_LEDS; }

  void clear() { memset(pixels, 0, sizeof(pixels)); }

  void fill(RgbColor c) {
    for (uint16_t i = 0; i < NUM_LEDS; i++) {
      pixels[i] = c;
    }
  }

  void setPixel(int idx, RgbColor c) {
    if (idx >= 0 && idx < (int)NUM_LEDS) {
      pixels[idx] = c;
    }
  }

  void addPixel(int idx, RgbColor c) {
    if (idx >= 0 && idx < (int)NUM_LEDS) {
      uint16_t r = (uint16_t)pixels[idx].r + c.r;
      uint16_t g = (uint16_t)pixels[idx].g + c.g;
      uint16_t b = (uint16_t)pixels[idx].b + c.b;
      pixels[idx].r = (r > 255) ? 255 : (uint8_t)r;
      pixels[idx].g = (g > 255) ? 255 : (uint8_t)g;
      pixels[idx].b = (b > 255) ? 255 : (uint8_t)b;
    }
  }

  // Sum of (R+G+B) across all pixels for current estimation
  uint32_t channelSum() const {
    uint32_t sum = 0;
    for (uint16_t i = 0; i < NUM_LEDS; i++) {
      sum += (uint32_t)pixels[i].r + pixels[i].g + pixels[i].b;
    }
    return sum;
  }

  // Push buffer to WS2812B via RMT with global scale (0..255)
  void show(uint8_t scale = 255) {
    size_t idx = 0;
    for (uint16_t p = 0; p < NUM_LEDS; p++) {
      uint8_t g = (uint8_t)(((uint16_t)pixels[p].g * scale) / 255U);
      uint8_t r = (uint8_t)(((uint16_t)pixels[p].r * scale) / 255U);
      uint8_t b = (uint8_t)(((uint16_t)pixels[p].b * scale) / 255U);
      const uint8_t grb[3] = {g, r, b};

      for (uint8_t c = 0; c < 3; c++) {
        uint8_t byteVal = grb[c];
        for (int8_t bit = 7; bit >= 0; bit--) {
          if (byteVal & (1U << bit)) {
            // WS2812B '1' bit: 0.8us HIGH, 0.4us LOW
            _rmtBuf[idx].level0 = 1;
            _rmtBuf[idx].duration0 = 8;
            _rmtBuf[idx].level1 = 0;
            _rmtBuf[idx].duration1 = 4;
          } else {
            // WS2812B '0' bit: 0.4us HIGH, 0.8us LOW
            _rmtBuf[idx].level0 = 1;
            _rmtBuf[idx].duration0 = 4;
            _rmtBuf[idx].level1 = 0;
            _rmtBuf[idx].duration1 = 8;
          }
          idx++;
        }
      }
    }

#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    rmtWrite(_pin, _rmtBuf, NUM_LEDS * 24, RMT_WAIT_FOR_EVER);
#else
    if (_rmt) {
      rmtWriteBlocking(_rmt, _rmtBuf, NUM_LEDS * 24);
    }
#endif
    delayMicroseconds(60); // WS2812B >50us latch reset
  }

private:
  uint8_t _pin = 0;
#if !(defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3))
  rmt_obj_t *_rmt = nullptr;
#endif
  rmt_data_t _rmtBuf[NUM_LEDS * 24];
};

// Computes combined brightness scale (0..255) so total pod draw stays <=
// maxCurrentMa
template <uint16_t N_STRIP, uint16_t N_BTN>
static inline void
showPowerLimited(Ws2812Strip<N_STRIP> &strip, Ws2812Strip<N_BTN> &btn,
                 uint8_t userBrightness, uint16_t maxCurrentMa,
                 uint16_t mcuOverheadMa = 220) {

  uint32_t rawSum = strip.channelSum() + btn.channelSum();
  // Apply userBrightness (0..255) first
  uint32_t scaledSum = (rawSum * userBrightness) / 255U;

  // Each color channel at 255 draws ~19 mA on WS2812B (~57 mA full white pixel)
  uint32_t estLedMa = (scaledSum * 19U) / 255U;
  uint32_t budgetMa = (maxCurrentMa > mcuOverheadMa + 150U)
                          ? (maxCurrentMa - mcuOverheadMa)
                          : 250U;

  uint8_t finalScale = userBrightness;
  if (estLedMa > budgetMa && estLedMa > 0) {
    uint32_t capped = ((uint32_t)userBrightness * budgetMa) / estLedMa;
    finalScale = (capped > 255U) ? 255 : (uint8_t)capped;
  }

  btn.show(finalScale);
  strip.show(finalScale);
}

#endif // WS2812_DRIVER_H
