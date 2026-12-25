# Research Notes — MQ-3 (Flying Fish) + Arduino Nano Alcohol Detector

Grounded technical synthesis compiled before writing code and wiring instructions. Claims are tied to cited sources; discrepancies between module clones and datasheets are explicitly flagged.

## Summary

A reliable DIY alcohol detector with an Arduino Nano, Flying Fish MQ-3 module, 16x2 LCD, and buzzer hinges on four practical realities: (1) the MQ-3's internal heater draws **~150–170 mA** continuously and requires burn-in/preheating for stable baselines, (2) the Arduino Nano's USB 5V rail drops to **~4.6–4.7 V** across its protection Schottky diode, (3) Flying Fish clones ship with varying onboard load resistors (`R_L`), and (4) I2C LCD backpacks vary in both address (`0x27` vs `0x3F`) and PCF8574 pin mapping. Our design addresses all four: ratiometric `Rs/R0` math cancels both `R_L` and USB rail voltage in resistance-ratio calculations, `hd44780_I2Cexp` auto-detects the LCD, and a dedicated calibrator sketch measures your exact board's thresholds.

---

## 1. MQ-3 Sensor Specifications (Datasheet)

- **Sensing material:** Tin dioxide ($\text{SnO}_2$) semiconductor layer whose conductivity rises (resistance $R_s$ drops) in the presence of ethanol vapor ([SparkFun MQ-3 datasheet](https://vertexaisearch.cloud.google.com/grounding-api-redirect/AUZIYQHWF8CwnxvfjS5sRfGUWHJ-iKqHfqUuDC_0eLOnLcB5uRAymDm6CPEZ0-ypASGv-GiRL-tOhQv0DgCmaYlxiAKhNMMwtKdPfMtCvGYpdL95ql02zOSPbJg4gr52AWjvDyz1pDuKSHRMJQ==), [Mouser / Hanwei MQ-3 datasheet](https://vertexaisearch.cloud.google.com/grounding-api-redirect/AUZIYQFvCDKb4hw9eJEJccU4ODL3cAE_P4a4fnMtboONsmgugGg3xSWjezASnq-y0eD8i5nogejaoy-qhS7dHRrWMk4XQcbudL16cX1r2MhFvUEN5AETLET6Mjt_OXhivFm1WKjskb5ftvfEM9f7k0tY9_9MvvlupGlFwg-JFMpYcq_Gj0B37g=)).
- **Detection range:** `0.05 mg/L` to `10 mg/L` alcohol vapor.
- **Operating & heater voltage ($V_c$, $V_H$):** `5V ± 0.1V`.
- **Heater resistance ($R_H$):** ~`31–33 Ω` at room temperature (some modules add a small series SMD resistor such as `5.1 Ω` in the heater path — [jumperly.dev](https://vertexaisearch.cloud.google.com/grounding-api-redirect/AUZIYQEamEJLzvkWLN5h9ubidCPYujLvShVeSwMAlD1ePl6VmGaWBqHAJ-nYKxyg2Gt54q8-zzITc7d6QvL5xRAENX0EHHU4HhGpJ71fE1yW1e8siqDNVWrNQz0uNw==)).
- **Heater current / power:** ~`150–170 mA` (datasheet heating consumption ≤ 750–900 mW).
- **Sensitivity definition ($S$):** $R_s(\text{in air}) / R_s(0.4\text{ mg/L alcohol}) \ge 5$; resistance at `0.4 mg/L` is specified in the `2–20 kΩ` range (unit-to-unit spread is wide!).
- **Recommended preheat:**
  - *First-time factory burn-in:* **24–48 hours** continuous 5V power (per datasheet).
  - *Session warm-up:* **~10–20 minutes** for stable analytical readings (short hobby demonstrations typically observe reasonable qualitative stability after 3–5 minutes).
- **Cross-sensitivity & limitations:** Reacts strongly to ethanol/isopropyl alcohol vapor (hand sanitizer, mouthwash), moderately to gasoline/benzene/smoke, and drifts with ambient temperature and humidity.

## 2. Flying Fish MQ-3 Breakout Module

- **Interface:** 4 pins (`VCC`, `GND`, `DO`, `AO`) — always check the silkscreen order on your exact board revision.
- **Onboard circuitry:** `LM393` dual voltage comparator, blue `10 kΩ` trimpot, `PWR` LED, and `DO` status LED ([microcontrollerslab.com](https://vertexaisearch.cloud.google.com/grounding-api-redirect/AUZIYQHK0SfVtNHeSINErgE16MS1XKKwOAfqtmx7XZarupfwItL-IZIIL-qyFpdpyH9muMyf9jyEC5tnsFLeiLc7BlQbN6wjh4k6mNpyKiWbv5M09nBt15DZPWbHQvhSruEtpiNFWcIfRu8ISv73ykzdkOrmzn5pas2WhXsIdg==), [lastminuteengineers.com](https://vertexaisearch.cloud.google.com/grounding-api-redirect/AUZIYQFs94Nu6X7mXAEXwcORFXNaWrzfQ37jMPUKeF7fOGXNQz5dXHtFTBUSMCEfA7hDaF1eR3yM0p2Mu8esMkknuD-4UeK1t1rn6rscZD75DjDXDUD-TzEh0qxkLAVir9BbxDidQqsHIhp1Z_1V3sFIrXiPj3F1YO7w0Qfjw==)).
- **Digital output (`DO`) polarity:** Standard LM393 breakout boards pull `DO` **LOW** (and turn the `DO` LED ON) when alcohol exceeds the trimpot threshold, and output **HIGH** in clean air.
- **Load resistor (`R_L`) discrepancy across sources (important!):**
  - Bare Hanwei MQ-3 datasheet recommends `R_L` ≈ `200 kΩ` (adjustable `100–470 kΩ`) for maximum low-concentration sensitivity.
  - Generic/clone "Flying Fish" schematics report **`1 kΩ`** (`102`) in some teardowns ([jumperly.dev](https://vertexaisearch.cloud.google.com/grounding-api-redirect/AUZIYQEamEJLzvkWLN5h9ubidCPYujLvShVeSwMAlD1ePl6VmGaWBqHAJ-nYKxyg2Gt54q8-zzITc7d6QvL5xRAENX0EHHU4HhGpJ71fE1yW1e8siqDNVWrNQz0uNw==)) and **`10 kΩ`** (`103`) or **`200 kΩ`** (`204`) in others.
  - *Impact:* A `1 kΩ` `R_L` produces very low clean-air voltage (~0.01–0.05 V) and compresses dynamic range compared to `10–200 kΩ`. Using ratiometric `Rs/R0` + measuring delta-above-baseline via `mq3_calibrator.ino` handles all three variants cleanly.

## 3. Curve-Fitting Math & Ratiometric ADC Trick

From `MQSensorsLib` / `MQUnifiedsensor` ([github.com/miguel5612/MQSensorsLib](https://vertexaisearch.cloud.google.com/grounding-api-redirect/AUZIYQEXfT_dRkJv-tkYRz1eN_xep3w1bzXjqRh0a2Bqe9bnQEpViq86yCI5Km-vNwUQ49bFUhSRZW3ueRTunVaDDDmhEsn6a0xSTZtGZYLG_xcftzyAqJ71vMDQyX0IbjYU0uM=)):
- Power-law model for MQ-3 alcohol concentration in **mg/L**:
  $$\text{BrAC (mg/L)} = 0.3934 \times \left(\frac{R_s}{R_0}\right)^{-1.504}$$
  Check at calibration point $R_s/R_0 = 1.0$: gives `0.3934 ≈ 0.40 mg/L` (matches datasheet definition of $R_0$!).
- Typical clean-air ratio: `RatioMQ3CleanAir = 60` ($R_s(\text{air})/R_0 \approx 60$).
- **Why `R_L` and `V_c` cancel out in our code:**
  Because the ATmega328P default ADC reference is tied to `5V` (`AVCC`), if the MQ-3 `VCC` is powered by that exact same `5V` rail:
  $$\frac{R_s}{R_L} = \frac{1023 - \text{ADC}}{\text{ADC}}$$
  $$\frac{R_s}{R_0} = 60 \times \frac{(1023 - \text{ADC}) / \text{ADC}}{(1023 - \text{ADC}_{\text{air}}) / \text{ADC}_{\text{air}}}$$
  This removes sensitivity to both unknown `R_L` and the Arduino Nano's USB Schottky diode drop (`MBR0520` / `SS1P3L`, bringing `5V` down to ~`4.6–4.7 V`). Note that `V_c` still affects heater coil power ($\propto V^2$).

## 4. Arduino Nano Hardware Quirks

- **I2C pins:** `A4 = SDA`, `A5 = SCL` (no internal pull-up resistors on Nano PCB, though standard PCF8574 LCD backpacks include onboard pull-ups — [docs.arduino.cc/hardware/nano](https://vertexaisearch.cloud.google.com/grounding-api-redirect/AUZIYQHtANXbGCZFCcFLMMsOigC8sqKBsLk2DGZdf5ALItSfsK_m0Tt5I8H1JZMpooGWaGp3Q5j9u-xxuXYJrfQEekIunWa43DwtYPgrmPu3cVG2YrrUFlkAhfsEcJ4J4GA==)).
- **I/O current limits:** `20 mA` recommended, `40 mA` absolute max per pin, `200 mA` total across all I/O pins.
- **3.3V pin:** Only `50 mA` max (from USB-serial chip) — do NOT use for MQ-3 or LCD.
- **Bootloader:** Many CH340 clones use the legacy `ATmegaBOOT` (`57600` baud) → select **`ATmega328P (Old Bootloader)`** in Arduino IDE.
- **ADC multiplexing:** Discarding one dummy `analogRead()` before averaging stabilizes sample-and-hold readings, especially with higher impedance dividers.

## 5. Educational Legal Context (India)

Under **Section 185 of the Motor Vehicles Act, 1988**, India's statutory drunk-driving limit is **30 mg of alcohol per 100 mL of blood** (`0.030% BAC`), which maps via a standard `2100:1` blood-to-breath partition ratio to approximately **0.143 mg/L BrAC** (often rounded to `0.15 mg/L` in breath tester tables). This is included strictly for educational scale comparison — `% BAC ≈ mg/L × 0.21`.

## 6. Uncertainties and Gaps

1. **Exact `R_L` and series heater resistor on your specific Flying Fish unit:** Vendor clones vary (`1kΩ` vs `10kΩ` vs `200kΩ`). Inspect the SMD code next to `AO`/`GND` on your board to confirm.
2. **True `RatioMQ3CleanAir`:** Datasheet `S ≥ 5` allows wide individual variation between sensors; `60` is a curve-graph nominal value, NOT a certified constant. Without a known ethanol vapor reference standard (e.g., `0.4 mg/L` simulator gas), `~mg/L` and `~%BAC` values are rough order-of-magnitude estimates only.
3. **Your exact LCD variant & buzzer type:** Confirm whether your LCD has a 4-pin I2C backpack (`alcohol_detector_i2c.ino`) or 16 bare pins (`alcohol_detector_parallel.ino`), and whether your buzzer is passive or active (`BUZZER_IS_PASSIVE`).
4. **Power source & `COM11`:** This machine showed an unidentified USB serial device on `COM11` — verify which port is your Nano before uploading.

## 7. Smart Auto-Zero & Drift-Tracking Research (Added in Smart Firmware)

1. **Trimmed-Mean Burst Filtering:** Dropping the top and bottom ~20% of a 15-sample burst (3 low, 3 high, average middle 9) rejects sudden electrical glitches from USB/relay/buzzer switching without the lag of a huge moving average.
2. **Slope + Variance Plateau Stabilization (instead of blind timer):** Tracking linear-regression slope (`ADC/s`), standard deviation ($\sigma$), and peak-to-peak range across a 10 s circular window (`20 × 500 ms`) detects true thermal equilibrium — finishing quickly when the Nano resets on an already-warm MQ-3, and staying patient during a cold start (observed live on this Nano: `680 → 671`, `-9 ADC/s` cold, slowing to `-2.4 to -3.0 ADC/s` with a detrended noise floor of `~6.3 ADC` / `sd ≈ 9–10` while drifting). Thresholds were tuned from that live capture (`|slope| <= 1.8 ADC/s`, `sd <= 8.5`, `range <= 28.0`) with `4` consecutive stable checks (`2.0 s`) and a `90 s` best-effort fallback.
3. **Asymmetric Automatic Baseline Correction (ABC):** Standard symmetric moving averages "learn" a continuous alcohol exposure as clean air (desensitization trap). Applying a faster downward factor (`ALPHA_DOWN = 0.025`) smoothly follows residual warm-up settling / fresher air, while heavily throttling upward updates (`ALPHA_UP = 0.0005`) and gating them behind `SAFE` state, small quiet band, low rate-of-rise (`<= 1.2 ADC/s`), and a `5 s` quiet hold prevents poisoning the zero baseline during real vapor exposure.
4. **Noise-Adaptive Thresholds & Zero-Referenced Estimates:** Measuring $\sigma$ at lock-in sets `warnThresh = max(60, 6 * sigma)` and `alertThresh = max(140, 2.1 * warnThresh)`. Subtracting the tiny clean-air model offset (`0.3934 * 60^-1.504 ≈ 0.00083 mg/L`) nails the calibrated environment to exact `0.000 mg/L` / `0.000 %BAC` / `0%`.
5. **Recovery State:** Because $\text{SnO}_2$ desorption lags after exposure, transitioning through a silent `RECOVER` state (until `delta < 35%` of `warnThresh`) gives clear visual feedback without buzzer annoyance.
6. **Measured Hardware Verification (this unit on `COM11`):** Once wired solidly to `5V` + `A0`, clean air settled to a rock-solid **`raw = 12–13`** (`zero = 13.4`), matching a **`1 kΩ` (`102`) `R_L`** Flying Fish MQ-3. Earlier miswired/underpowered readings sat dead-flat at `580–596` (`~2.7 V`) and brownout-reset the Nano. Sanitizer vapor ramped cleanly `13 → 28 → 41 → 62 → 92 → 122 → 148 → ~308` (`peak delta = +294.5`) while `zero` stayed locked at `13.4`. Final tuned thresholds: `WARN_MIN = 45`, `ALERT_MIN = 110`, `FULL_SCALE = 250`, plus `CAL_SUSPECT_HIGH_ADC = 450` warning guard.
