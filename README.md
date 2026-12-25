# Alcohol Detector — Arduino Nano + Flying Fish MQ-3 + 16x2 LCD + Buzzer

Complete, ready-to-build DIY alcohol detector kit with researched hardware notes, wiring diagrams, calibration utilities, and verified Arduino Nano sketches.

> **Safety Disclaimer:** This is an **educational / hobby prototype ONLY**. MQ-3 tin-dioxide ($\text{SnO}_2$) sensors drift with ambient temperature, humidity, burn-in state, and age, and respond to interfering vapors (hand sanitizer, perfume, smoke, gasoline, acetone). **Never** use this device for legal, driving, or medical Blood Alcohol Concentration (BAC) decisions.

## Project Contents

| Path | Purpose |
| :--- | :--- |
| [alcohol_detector_i2c/alcohol_detector_i2c.ino](alcohol_detector_i2c/alcohol_detector_i2c.ino) | **Main sketch** for 16x2 LCD with **4-pin I2C backpack** (`hd44780_I2Cexp`, auto-detects `0x27` / `0x3F`). Features **trimmed-mean filtering**, **smart auto-zero stabilization** (slope + std-dev + range over a 10 s window), **noise-adaptive thresholds**, **asymmetric ABC drift tracking**, **recovery state**, peak hold, 3 LCD display modes, fault check, and active-LOW buzzer support. |
| [alcohol_detector_parallel/alcohol_detector_parallel.ino](alcohol_detector_parallel/alcohol_detector_parallel.ino) | **Fallback sketch** if your 16x2 LCD has **16 bare header pins** (no I2C backpack). Uses `hd44780_pinIO` from the `hd44780` library. |
| [tools/i2c_scanner/i2c_scanner.ino](tools/i2c_scanner/i2c_scanner.ino) | Quick scanner to confirm I2C LCD backpack wiring and address (`0x27` or `0x3F`). |
| [tools/mq3_calibrator/mq3_calibrator.ino](tools/mq3_calibrator/mq3_calibrator.ino) | CSV Serial logger to watch warm-up stabilization, measure your exact clean-air baseline, test peak vapor reading, and check the blue trimpot (`DO`). |
| [WIRING.md](WIRING.md) | Complete pinout tables, ASCII schematics, Flying Fish MQ-3 board anatomy, power rail warning, active vs passive buzzer check. |
| [RESEARCH_NOTES.md](RESEARCH_NOTES.md) | Verified technical specs, datasheet curve math (`Rs/R0`, power-law constants, ratiometric cancellation of `RL` and USB diode drop), cross-sensitivities, legal context, and known uncertainties/gaps. |
| [PARTS_CHECKLIST.md](PARTS_CHECKLIST.md) | Inventory checklist comparing what you already have against small supporting parts worth keeping handy. |

## Required Arduino Libraries (Already Installed Here)

Verified on this machine via `arduino-cli`:
- Core: `arduino:avr` (`1.8.8`)
- `hd44780` (`1.3.2`) — used by both `alcohol_detector_i2c.ino` (auto-detects I2C address & PCF8574 pinout!) and `alcohol_detector_parallel.ino` (`hd44780_pinIO`)
- `Wire` (built-in)

> Note: On this PC, `OneDrive\Documents\Arduino\libraries\LiquidCrystal` was found to be a OneDrive cloud-only placeholder, so using `hd44780_pinIO` avoids build failures while staying faster and API-compatible.

> If compiling on another computer, install **`hd44780`** by Bill Perry from Arduino IDE → Library Manager.

## Quick-Start Build Order

1. **Check your parts** using [PARTS_CHECKLIST.md](PARTS_CHECKLIST.md) — identify whether your LCD is **4-pin I2C** or **16-pin parallel**, and whether your buzzer is **active** or **passive** (see [WIRING.md](WIRING.md)).
2. **Wire the circuit** using [WIRING.md](WIRING.md). Keep the MQ-3 mesh unobstructed and use a stable 5V supply (≥ 1 A adapter/power bank or solid USB port).
3. **(Optional) Verify LCD address** by uploading `tools/i2c_scanner/i2c_scanner.ino` and opening Serial Monitor at `9600` baud.
4. **Burn-in & calibrate the MQ-3** (important!):
   - *First time ever:* Leave MQ-3 powered at 5V continuously for **24–48 hours** if you want stable, repeatable readings (still fine for a quick functional test after 3–5 minutes).
   - *Every session:* On power-up, the smart auto-zero routine watches a rolling 10 s window and locks the current environment as **zero** once the sensor plateaus (no fixed blind timer; 90 s max fallback).
   - For deeper diagnostics or peak capture, upload `tools/mq3_calibrator/mq3_calibrator.ino`, open Serial Monitor (`9600` baud), wait until `raw_adc` stops drifting downward, send `r` to reset stats, then hold an **alcohol-dampened cotton swab / hand sanitizer ~5–10 cm away** (never drip liquid onto the metal mesh!). Record peak `delta_from_min`.
5. **Tune threshold floors (optional)** in `alcohol_detector_i2c.ino`:
   - `WARN_MIN_DELTA_ADC` ≈ 25–35% of your measured peak delta (auto-scales higher if room noise is high).
   - `ALERT_MIN_DELTA_ADC` ≈ 55–65% of your measured peak delta.
   - Confirmed for your build: `BUZZER_IS_PASSIVE = 0` and `BUZZER_ACTIVE_LOW = 1` in `alcohol_detector_i2c.ino` (matches a 3-pin active-LOW buzzer module: `VCC → 5V`, `GND → GND`, `I/O → D8`).
6. **Upload `alcohol_detector_i2c.ino`** (you have a 4-pin I2C LCD, so you do **not** need `alcohol_detector_parallel.ino`).

## Arduino IDE Upload Settings (Nano)

| Setting | Value |
| :--- | :--- |
| **Board** | `Arduino Nano` |
| **Processor** | **`ATmega328P`** *(New Bootloader, 115200 baud — verified on your CH340 Nano at `COM11`! Try `Old Bootloader` only if using a different clone)* |
| **Port** | Select the COM port that appears when you plug in the Nano |
| **Serial Monitor Baud** | `9600` |

## Serial Monitor Commands (`alcohol_detector_i2c.ino`)

| Key | Action |
| :--- | :--- |
| `z` / `c` | Restart smart auto-zero calibration in current environment |
| `f` | Force immediate zero lock right now (quick bench demo) |
| `m` | Cycle LCD Line 2: `[#######-------]` full-width bar → `~0.14mg ~0.030%` → `Z 248 +  0 P 195` (Line 1 always shows `DET:xxx%`) |
| `a` | Toggle Asymmetric ABC drift tracking ON/OFF (ON by default) |
| `r` | Reset session peak tracker |
| `p` | Play short buzzer test beep |
| `?` | Print full diagnostics (zero baseline, noise floor, adaptive thresholds) |

## Troubleshooting

| Symptom | Most Likely Cause | Fix |
| :--- | :--- | :--- |
| Upload error `stk500_getsync()` | Old bootloader on Nano clone | Switch **Tools → Processor** to `ATmega328P (Old Bootloader)` |
| No COM port shows up | Charge-only USB cable or missing CH340 driver | Try a data Mini-USB cable; install WCH CH340 driver on Windows |
| LCD backlight ON, blank/boxes | Contrast pot misadjusted | Slowly turn the small blue screw on the back of the I2C backpack |
| LCD stays dark / `hd44780 status != 0` | `SDA`/`SCL` swapped or loose wire | Confirm `SDA → A4`, `SCL → A5`, `VCC → 5V`, `GND → GND`, run `i2c_scanner` |
| LCD flickers / Nano resets | MQ-3 heater (~150–170 mA) sagging weak USB 5V | Use a 5V 1A–2A USB wall adapter/power bank and add a `100µF` cap across MQ-3 `VCC`–`GND` |
| Buzzer stays ON constantly or inverted | `BUZZER_ACTIVE_LOW` / `BUZZER_IS_PASSIVE` mismatch | For a 3-pin active-LOW module keep `BUZZER_IS_PASSIVE = 0`, `BUZZER_ACTIVE_LOW = 1` |
| Constant alarm right after boot | Sensor still warming up or thresholds too low | Wait 5–15 min, send `c` in clean air, then recalibrate thresholds |
| Very low readings even with sanitizer | `1kΩ` `RL` board variant or cold heater | Verify MQ-3 `PWR` LED is lit and module feels slightly warm; check peak in `mq3_calibrator` |
| Alcohol reading takes long to return to `SAFE` | Normal MQ-3 recovery time | Wait 30–120 s in moving fresh air; fan gently (don't drip liquid on mesh) |
