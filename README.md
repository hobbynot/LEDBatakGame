# BATAK 10-Pod Wireless Reaction Game

A fast-paced **1 Master + 10 Standalone Wireless Target Pods** reaction game built on **ESP32-S3** (Master) and **ESP32-C3 SuperMini** (Pods) using **ESP-NOW (< 3 ms latency)** + a **Live HTML5 Web Dashboard**.

**Zero external Arduino libraries required** — both sketches use the built-in ESP32 hardware RMT peripheral, ESP-NOW, NVS `Preferences`, and `WebServer` included in the official `esp32` Arduino core.

---

## Project Structure

```text
LEDBatakGame/
├── BatakMaster_S3/
│   ├── BatakMaster_S3.ino     # Master Controller firmware (ESP32-S3)
│   ├── BatakProtocol.h        # Shared binary ESP-NOW protocol + CRC8
│   └── WebDashboard.h         # Embedded live Scoreboard, Settings & Pairing UI
├── BatakPod_C3/
│   ├── BatakPod_C3.ino        # Target Pod firmware — flash identical code to all 10 pods!
│   ├── BatakProtocol.h        # Shared binary ESP-NOW protocol + CRC8
│   └── Ws2812Driver.h         # Hardware RMT WS2812B driver + 2500mA power limiter
└── README.md
```

---

## Hardware Wiring (Per Wireless Pod — `ESP32-C3 SuperMini`)

```text
  [5V 4A-5A Supply / 2S Battery + 5V 5A Buck]
     ├── 5V ──┬──> ESP32-C3 SuperMini (5V pin)
     │        ├──> 74AHCT125 (VCC pin 14) + 100nF bypass cap to GND
     │        ├──> Button 8-LED WS2812B Ring (5V)
     │        └──> 3m WS2812B Strip (5V, 180 LEDs)  [+ 1000µF 10V cap across 5V & GND]
     │              (Tip: also inject 5V+GND at far end of 3m strip to prevent voltage drop)
     └── GND ─┴──> Common GND across C3, 74AHCT125 (GND, 1OE, 2OE), Button Switch, and LEDs

  ESP32-C3 SuperMini Safe Pins:
     GPIO 3  ───────────────────────────────> Arcade Button Microswitch (NO) ──> GND
     GPIO 4  ──> 74AHCT125 (1A -> 1Y) ──> 330Ω ──> 3m WS2812B Strip DIN (LED 0 at Button end)
     GPIO 5  ──> 74AHCT125 (2A -> 2Y) ──> 330Ω ──> Button 8-LED Ring DIN
     GPIO 8  ──> Onboard Blue Status LED (built-in)
```

> **74AHCT125 Unused Pins Note:** Tie `1OE` (Pin 1) and `2OE` (Pin 4) to `GND` to enable the two output channels. Tie unused enable/input pins (`3OE`, `3A`, `4OE`, `4A`) to `GND` or `VCC`.

---

## Arduino IDE Upload Settings

### 1. Flashing the Master (`BatakMaster_S3/BatakMaster_S3.ino`)
* **Board:** `ESP32S3 Dev Module`
* **USB CDC On Boot:** `Enabled` *(enables Serial Monitor over native USB)*
* **Wi-Fi / Upload Defaults:** Standard defaults (`115200` baud Serial Monitor)

### 2. Flashing All 10 Pods (`BatakPod_C3/BatakPod_C3.ino`)
Flash the **exact same sketch** onto every pod — no hardcoded IDs needed:
* **Board:** `ESP32C3 Dev Module`
* **USB CDC On Boot:** `Enabled`

---

## Pairing & Playing

1. Power on the **ESP32-S3 Master** and your **ESP32-C3 Pods**.
   * Brand-new unassigned pods (`ID = 0`) gently breathe **Purple** on their button LEDs.
2. Connect your phone, tablet, or laptop Wi-Fi to:
   * **SSID:** `BATAK-Master`
   * **Password:** `batak1234`
3. Open a browser and go to **`http://192.168.4.1`**.
4. **Wireless Pairing (One-Time Setup — saved permanently in Flash):**
   * On the **10 Wireless Target Pods** grid, click **`Pair`** on **POD #1**.
   * Tap the physical arcade button on Pod #1 — it sweeps Cyan to confirm and turns calm breathing **Blue**!
   * Repeat for Pods #2 through #10 *(or assign them directly from the Unassigned Pods MAC list at the bottom of the page)*.
5. **Play BATAK:**
   * Adjust **Game Duration** (e.g., `60s`), **Target Travel Time** (e.g., `1500 ms`), or **Active Button & Strip Color** (default **Bright Amber `#FFB400`**).
   * Press **START BATAK GAME**:
     * All paired buttons turn **Solid Blue** (3m strips Off).
     * One random pod activates: its button glows **Amber** while a bright comet travels down the 3m strip toward the button over the configured reaction window.
     * **Hit Active Pod in time:** Button flashes **Green**, logs exact reaction time in milliseconds, adds +1 point, and **immediately** lights the next random pod.
     * **Press Wrong (Idle Blue) Pod:** Pressed pod flashes **Red** (0 point penalty) while the active pod continues uninterrupted.
     * **Timeout:** Pod flashes **Red** briefly and the next random pod lights immediately.
