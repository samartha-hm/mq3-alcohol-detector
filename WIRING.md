# Wiring & Hardware Reference

## 1. Flying Fish MQ-3 Module Anatomy

The "Flying Fish" MQ-3 breakout board mounts the bare 6-pin MQ-3 sensor onto a 4-pin PCB with an **LM393 voltage comparator**, a **blue multi-turn trimpot**, and **two indicator LEDs**:

```text
           +-------------------------+
           |    ( Metal Mesh Cap )   |
           |        MQ-3 SnO2        |
           |    [Gets warm in use!]  |
           +-------------------------+
           |  [R_L]   [10k Trimpot]  |  <- Check SMD code on R_L (102/103/204)
           | [LM393]  [PWR] [DO LED] |  <- DO LED lights when DO goes LOW
           +-------------------------+
             |     |     |     |
            VCC   GND   DO    AO        <- Read silkscreen on YOUR board!
```

| Pin | Signal | Connect To (Nano) | Notes |
| :--- | :--- | :--- | :--- |
| `VCC` | +5V DC | `5V` (or external regulated 5V) | Heater draws ~150–170 mA continuously; warms to ~300 °C internally (warm to touch). |
| `GND` | Ground | `GND` | Shared common ground with Nano, LCD, and buzzer. |
| `DO` | Digital Out | `D2` *(optional)* | LM393 comparator output: typically **HIGH (5V)** in clean air, **LOW (0V)** when alcohol exceeds blue trimpot threshold. |
| `AO` | Analog Out | `A0` | Continuous voltage from the `Rs`/`R_L` divider. Rises as alcohol concentration rises. |

> **Important:** Double-check the **silkscreen order** on your module — some Flying Fish revisions order pins `VCC, GND, DO, AO`, while others use `AO, DO, GND, VCC`. Never trust position alone!

> **Optional R_L check:** Look at the small SMD resistor connected between `AO` and `GND` (commonly marked `102` = 1 kΩ, `103` = 10 kΩ, or `204` = 200 kΩ). Our main sketch uses **ratiometric `Rs/R0`**, so the math cancels `R_L` automatically — however, a `1kΩ` board gives a much lower raw ADC swing than a `10kΩ–200kΩ` board, which is why running `tools/mq3_calibrator` is recommended.

---

## 2. Primary Wiring: Arduino Nano + 16x2 **I2C** LCD (4 Pins)

Use this with [alcohol_detector_i2c/alcohol_detector_i2c.ino](alcohol_detector_i2c/alcohol_detector_i2c.ino).

| Module | Module Pin | Arduino Nano Pin | Notes |
| :--- | :--- | :--- | :--- |
| **MQ-3 (Flying Fish)** | `VCC` | `5V` | Regulated 5V rail (see Power Notes below) |
| **MQ-3 (Flying Fish)** | `GND` | `GND` | Add `100µF` electrolytic cap across MQ-3 `VCC`–`GND` if unstable |
| **MQ-3 (Flying Fish)** | `AO` | `A0` | Analog gas reading |
| **MQ-3 (Flying Fish)** | `DO` | `D2` | Optional diagnostic (safe to leave disconnected) |
| **16x2 I2C LCD** | `VCC` | `5V` | |
| **16x2 I2C LCD** | `GND` | `GND` | |
| **16x2 I2C LCD** | `SDA` | `A4` | Hardware I2C SDA on classic Nano |
| **16x2 I2C LCD** | `SCL` | `A5` | Hardware I2C SCL on classic Nano |
| **Active-LOW Buzzer Module** | `VCC` | `5V` | 3-pin active-LOW module (`VCC`, `GND`, `I/O`) |
| **Active-LOW Buzzer Module** | `GND` | `GND` | |
| **Active-LOW Buzzer Module** | `I/O` (or `IN`/`S`) | `D8` | **`LOW` = ON (beep), `HIGH` = OFF (silent)** — configured in `alcohol_detector_i2c.ino`! |
| **Green LED *(opt.)*** | Anode (`+`, long leg) | `D9` via `220–330Ω` | Safe indicator (cathode to `GND`) |
| **Red LED *(opt.)*** | Anode (`+`, long leg) | `D10` via `220–330Ω` | Warning / Alert indicator (cathode to `GND`) |

### ASCII Schematic (I2C Version)

```text
                      +5V Rail (USB / Reg. 5V >= 1A)
                       |         |         |         |
                  +----+    +----+    +----+    +----+
                  |         |         |         |
              [100uF*]   MQ-3 VCC   LCD VCC   Buzzer VCC
              (+ to 5V)  (Flying)   (I2C 16x2)(Active-LOW)
              (- to GND)  |  |  |     |  |  |   |     |
                  |      GND DO AO   GND SDA SCL GND  I/O
                  |       |  |  |     |  |   |   |     |
                  GND   GND  D2 A0   GND A4  A5 GND   D8
                             \  |        |   |         |
                      +--------- Arduino Nano ---------+
                      |  D9* (Green LED)   D10* (Red)  |
                      +-------|----------------|-------+
                             220R             220R
                             GRN              RED
                             LED              LED
                              |                |
                              +-------+--------+
                                     GND
  (* = optional / recommended for extra stability)
```

---

## 3. Fallback Wiring: Standard **16-Pin Parallel** 16x2 LCD (No I2C Backpack)

Use this with [alcohol_detector_parallel/alcohol_detector_parallel.ino](alcohol_detector_parallel/alcohol_detector_parallel.ino).

| LCD Pin | Label | Connect To | Notes |
| :---: | :---: | :--- | :--- |
| 1 | `VSS` | `GND` | |
| 2 | `VDD` | `5V` | |
| 3 | `VO` | Middle pin of `10kΩ` pot | Outer pot legs → `5V` and `GND` (sets contrast!) |
| 4 | `RS` | `D12` | |
| 5 | `RW` | `GND` | Write-only mode |
| 6 | `E` | `D11` | |
| 7–10 | `D0–D3` | *Unconnected* | 4-bit mode |
| 11 | `D4` | `D5` | |
| 12 | `D5` | `D4` | |
| 13 | `D6` | `D3` | |
| 14 | `D7` | `D6` | |
| 15 | `A` | `5V` via `220Ω` | Backlight anode (+) |
| 16 | `K` | `GND` | Backlight cathode (-) |

MQ-3 (`A0`, `D2`, `5V`, `GND`) and Buzzer (`D8`, `GND`) stay on the **exact same pins**.

---

## 4. Critical Power & Stability Notes

1. **MQ-3 heater current:** Draws roughly **150–170 mA** continuously (~0.8–0.9 W at 5V), plus ~20–30 mA for the Nano and ~20–30 mA for the LCD backlight (~220–250 mA total peak).
2. **USB Schottky diode drop on Nano:** On official and clone Nanos, USB 5V passes through a protection Schottky diode (`MBR0520` / `SS1P3L`), dropping the `5V` pin to **~4.6–4.7 V** under load.
   - Effect on `analogRead()`: Cancelled automatically by our **ratiometric `Rs/R0`** formula (when MQ-3 `VCC` comes from the same Nano `5V` rail!).
   - Effect on heater temperature: At 4.6V instead of 5.0V, heater power drops by $(4.6/5.0)^2 \approx 0.85$ (~15% less power). For best sensor stability, power with a solid **external regulated 5V (1A–2A)** supply wired to `5V` & `GND` (disconnect external `5V` while flashing over USB if unsure, OR supply 7–9V to `VIN` — avoid 12V to `VIN` as the linear regulator heats up noticeably under 250 mA!).
3. **Decoupling capacitor:** A `100µF` (10V or 16V) electrolytic capacitor across MQ-3 `VCC`–`GND` (watch polarity: stripe = `-` = `GND`) prevents voltage dips and I2C lockups.
4. **High-current buzzer safety:** Nano I/O pins are rated for **20 mA recommended / 40 mA absolute max**. Standard tiny piezo buzzers draw ~5–15 mA (safe with a `100–220Ω` series resistor). If you have a loud electromagnetic buzzer drawing > 25 mA, drive it via an NPN transistor (`2N2222` / `BC547`) with a `1kΩ` base resistor and `1N4148`/`1N4007` flyback diode across the buzzer.

---

## 5. How to Tell Active vs Passive Buzzer

| Check | Active Buzzer | Passive Buzzer |
| :--- | :--- | :--- |
| **Bottom view** | Sealed in black epoxy resin | Exposed green PCB / visible solder pads |
| **Stick 5V directly to `+` / `-`** | Emits a **steady continuous beep** | Only makes a single faint **click** |
| **Sketch setting** | `#define BUZZER_IS_PASSIVE 0` | `#define BUZZER_IS_PASSIVE 1` |
| **Code used** | `digitalWrite(HIGH / LOW)` | `tone(pin, freq)` / `noTone(pin)` |
