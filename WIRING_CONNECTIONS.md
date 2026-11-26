# BATAK 10-Pod Hardware Connection Guide

Complete pin-by-pin wiring guide using your exact workbench components:
* **10× Wireless Pods:** `ESP32-C3 SuperMini` + `5V 1A SMPS` + `4-Channel Bi-Directional Level Shifter (LV/HV, A1-A4 / B1-B4)` + `470 µF 35V` Electrolytic Cap + `104 (0.1 µF)` Ceramic Caps + `5–6 ft WS2812B Strip` + `8-LED Button Ring` + `Arcade Button Switch`
* **1× Master Controller:** `ESP32-S3 DevKit`

---

## 1. Wireless Target Pod Wiring (Build ×10 Inside Plastic Camera Boxes)

### Visual Wiring Diagram

```text
                       +---------------------------+
  230V AC Mains ------>|     5V 1A SMPS Module     |
                       |   +5V               GND   |
                       +----+-----------------+----+
                            |                 |
                +-----------+                 +-----------+
                |  (+) 470uF 35V Electrolytic (-)         |
                |  [===|===(Optional 2nd 470uF)==|===]    |  <-- Stripe (-) to GND!
                |                                         |
   +------------+------------------------------------+----+------------------+
   | 5V RAIL                                         | GND RAIL (Common GND) |
   |                                                 |                       |
   +--> ESP32-C3 [5V]              ESP32-C3 [GND] <--+                       |
   |    ESP32-C3 [3V3] --+--[104]--+                 |                       |
   |                     |         |                 |                       |
   |                     v         |                 |                       |
   |           +-------------------+-------------+  |                       |
   |           |  LV (3.3V)            HV (5V)  |<--+-- (from 5V Rail)      |
   |  GPIO 4 ->|  A1   [4-Ch Bi-Dir     B1      |----> 5-6ft Strip DIN      |
   |  GPIO 5 ->|  A2   Level Shifter]   B2      |----> Button 8-LED DIN     |
   |           |  A3                    B3      |      (unused)             |
   |           |  A4                    B4      |      (unused)             |
   |           |  GND                  GND      |<-----+                    |
   |           +---------------------------------+     |                    |
   |                                                   |                    |
   |  ESP32-C3 [GPIO 3] ---+---[Arcade Button NO]------+                    |
   |                       +111111111
   ---[104 Ceramic Cap]-------+  (EMI filter)      |
   |                                                                        |
   +--> 5-6ft WS2812B Strip [5V]      Strip [GND] <-------------------------+
   +--> Button 8-LED Ring   [5V]       Ring [GND] <-------------------------+
```

---

### Pin-by-Pin Connection Table (Per Pod)

#### A. Power Distribution (`5V 1A SMPS` & Capacitors)

| From | To | Notes |
| :--- | :--- | :--- |
| `SMPS +5V` | `470 µF 35V` Capacitor **`+` (longer leg)** | Put capacitor as close to SMPS/C3 power entry as possible *(2× `470 µF` in parallel = `940 µF` is even better!)* |
| `SMPS GND` | `470 µF 35V` Capacitor **`-` (white stripe)** | Common ground for the entire pod |
| `SMPS +5V` | `ESP32-C3 SuperMini` → **`5V`** pin | **Disconnect SMPS when plugging USB-C into PC!** |
| `SMPS +5V` | `Level Shifter` → **`HV`** pin | High-Voltage (5V) reference for shifter |
| `SMPS +5V` | `5–6 ft LED Strip` → **`5V`** pad | Single-end power is fine for 5–6 ft strip |
| `SMPS +5V` | `Button 8-LED Ring` → **`5V`** pad | Powers the 8 button pixels |
| `SMPS GND` | `ESP32-C3` **`GND`**, `Level Shifter` **`GND`** (both sides), `Strip` **`GND`**, `Button Ring` **`GND`**, `Button Switch` **`COM`** | **All GNDs MUST be connected together** |
| `ESP32-C3 3V3` | `104` Ceramic Capacitor → `ESP32-C3 GND` | Filters high-frequency 2.4 GHz Wi-Fi noise *(non-polarized)* |
| `ESP32-C3 3V3` | `Level Shifter` → **`LV`** pin | Low-Voltage (3.3V) reference for shifter |

---

#### B. Signals (`ESP32-C3 SuperMini` ↔ `Level Shifter` ↔ LEDs & Button)

| `ESP32-C3` Pin | Connects To | Next Connection | Function |
| :--- | :--- | :--- | :--- |
| **`GPIO 3`** | Arcade Button **`NO`** terminal | Other switch terminal **`COM`** → **`GND`** *(add 1× `104` ceramic cap across `GPIO 3` & `GND`)* | Reaction Button input (`INPUT_PULLUP`, active LOW) |
| **`GPIO 4`** | Level Shifter **`A1`** | Level Shifter **`B1`** → `5–6 ft WS2812B Strip` **`DIN`** *(keep wire < 10 cm!)* | Traveling Comet LED Strip (`108` LEDs) |
| **`GPIO 5`** | Level Shifter **`A2`** | Level Shifter **`B2`** → `Button 8-LED Ring` **`DIN`** *(keep wire < 10 cm!)* | Button RGB Ring (`8` LEDs) |
| **`GPIO 8`** | *(Onboard Blue LED — do not wire)* | Built-in status blink | Heartbeat LED (1 blink/sec = running) |

> **DO NOT USE `GPIO 2`, `GPIO 8`, `GPIO 9` for the arcade button!** Those are boot-strapping pins on the ESP32-C3 SuperMini.

---

### Important Note About Your Blue `4 Bi-Directional Level Shifter` (`2N7002` + `1002`)

Your blue module uses **`7002` MOSFETs** with **`1002` (`10 kΩ`)** pull-up resistors (originally designed for slower 100–400 kHz I2C buses). WS2812B LEDs run faster at **800 kHz**. Follow these 3 rules so your LEDs don't flicker:

1. **Keep `B1` → Strip `DIN` and `B2` → Button `DIN` wires VERY SHORT (under 10 cm / 4 inches)** inside the camera box.
2. **Do NOT put a `330 Ω` resistor after `B1`/`B2`** with this `2N7002` module (the `10 kΩ` pull-up already limits current; extra resistance slows the rising edge further).
3. **If you notice flickering or random wrong colors on the strip:**
   * **Easy Speed-Up Fix:** Solder a **`1 kΩ` (or `2.2 kΩ`) resistor** between **`B1` and `HV` (`5V`)**, and another between **`B2` and `HV` (`5V`)**. This makes the rising edge **10× faster** for crisp 800 kHz WS2812B signals!
   * **Alternative Fix:** On very short (< 10 cm) wires inside the box, you can also test connecting `GPIO 4` / `GPIO 5` directly through a `330 Ω` resistor to `DIN` (bypassing the `2N7002` module), OR upgrade later to a dedicated push-pull **`74AHCT125`** IC.

---

### Physical Layout Inside the Plastic Camera Box (16' × 8' Plywood Board)

* **Strip Orientation:** Connect the **input end (`DIN`, arrows pointing AWAY from the box)** right at the camera box (`LED 0` at the button, `LED 107` at the far tip). In our firmware, the Style A pulse automatically starts at the far tip (`LED 107`) and travels **toward** the button (`LED 0`)! *(If arrows point toward the box instead, simply check **"Reverse 3m Strip Direction"** on the Web Dashboard—no rewiring needed!)*
* **Antenna Clearance:** Stick the `ESP32-C3 SuperMini` with foam tape so its tiny **ceramic antenna edge has 2–3 cm of open air** away from the SMPS transformer, `470 µF` capacitor, and thick copper wires.
* **USB Flashing Safety:** **Never power the C3 from the `5V 1A` SMPS and PC USB-C at the exact same time.** Unplug or switch off the SMPS whenever plugging USB-C into your laptop/PC.

---

## 2. Master Controller Wiring (`ESP32-S3 DevKit`)

For the current Web Dashboard phase, the **Master Controller needs zero external wiring**:

| Component | Connection | Notes |
| :--- | :--- | :--- |
| **`ESP32-S3 DevKit`** | Powered via **`5V` USB-C** adapter / power bank | Creates Wi-Fi `BATAK-Master` (pass: `batak1234`) & Dashboard at `http://192.168.4.1` |
| **Onboard RGB LED** | Built-in (`GPIO 48` / `RGB_BUILTIN`) | Blue = Lobby, Amber = Countdown, Green = Game Active |
| *(Optional External 5V)* | `5V` + `GND` with 1× `470 µF 35V` + 1× `104` cap | Only needed if powering S3 from a 5V SMPS instead of USB-C |

> **Mounting Tip for 16' × 8' Plywood Board:** Place the Master box near the **center** of the board (or on the same side as the camera boxes if the front face uses metallic ACP sheet) for maximum wireless reliability across all 10 pods.
