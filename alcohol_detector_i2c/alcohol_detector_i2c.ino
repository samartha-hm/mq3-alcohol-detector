/*
 * Smart Alcohol Detector — Arduino Nano + Flying Fish MQ-3 + 16x2 I2C LCD + Buzzer
 * ---------------------------------------------------------------------------------
 * Smart Signal Pipeline (built for SnO2 MOX sensor physics):
 *   1. Trimmed-Mean Burst Filter  — reads 15 samples (after 1 settle read), drops
 *                                   top/bottom 20% outliers, averages middle 9.
 *   2. Auto-Zero Stabilization    — instead of a blind fixed timer, watches a
 *                                   rolling 10s window of linear-regression slope,
 *                                   standard deviation, and peak-to-peak range.
 *                                   Locks the current environment as ZERO the moment
 *                                   the sensor actually plateaus (fast when already
 *                                   warm, patient when cold; 180s max fallback).
 *   3. Noise-Adaptive Thresholds  — measures ambient noise floor (sigma) at zero
 *                                   lock and scales WARN/ALERT safely above noise.
 *   4. Asymmetric ABC Drift Track — smoothly tracks slow downward warm-up tail and
 *                                   gentle ambient shifts to keep clean air at 0,
 *                                   while freezing upward tracking during gas spikes
 *                                   so real alcohol exposure is never zeroed out.
 *   5. Recovery State & Peak Hold — distinguishes live RECOVER (silent cooldown
 *                                   after an alert) and remembers peak exposure.
 *
 * SAFETY NOTICE:
 *   Educational / hobby prototype ONLY. MQ-3 sensors drift with temperature,
 *   humidity, and age and react to other vapors (sanitizer, perfume, smoke).
 *   DO NOT use for legal, driving, or medical BAC decisions.
 *
 * Hardware Connections (Arduino Nano ATmega328P — New Bootloader on COM11):
 *   MQ-3 VCC   -> 5V  (heater draws ~150-170 mA; add 100uF cap if LCD flickers)
 *   MQ-3 GND   -> GND
 *   MQ-3 AO    -> A0
 *   MQ-3 DO    -> D2  (optional diagnostic only; active-LOW via LM393)
 *   LCD  VCC   -> 5V
 *   LCD  GND   -> GND
 *   LCD  SDA   -> A4
 *   LCD  SCL   -> A5
 *   Buzzer VCC -> 5V  (3-pin active-LOW buzzer module)
 *   Buzzer GND -> GND
 *   Buzzer I/O -> D8  (LOW = ON / beep, HIGH = OFF / silent)
 *   Green LED  -> D9  (optional, via 220-330 ohm resistor to GND)
 *   Red LED    -> D10 (optional, via 220-330 ohm resistor to GND)
 *   Status LED -> D13 (built-in LED mirrors alert state)
 *
 * Serial Monitor Commands (9600 baud):
 *   z / c = restart smart auto-zero calibration in current environment
 *   f     = force immediate zero lock right now (for quick bench demos)
 *   m     = cycle LCD line 2 mode: [Bar %] -> [~mg/L ~%BAC] -> [Zero/Delta/Peak]
 *   a     = toggle Asymmetric ABC drift tracking ON/OFF
 *   r     = reset session peak tracker
 *   p     = play buzzer test beep
 *   ?     = dump full diagnostics & adaptive threshold settings
 */

#include <Arduino.h>
#include <Wire.h>
#include <hd44780.h>
#include <hd44780ioClass/hd44780_I2Cexp.h>
#include <math.h>

// ===================== USER CONFIGURATION =====================
#define BUZZER_IS_PASSIVE     0   // 0 = active buzzer module (HIGH/LOW), 1 = passive (tone)
#define BUZZER_ACTIVE_LOW     1   // 1 = LOW turns buzzer ON (3-pin active-LOW module)
#define USE_DO_DIAGNOSTIC     1   // 1 = read MQ-3 DO pin on D2 for Serial diagnostics
#define DEFAULT_DISPLAY_MODE  0   // 0 = Level bar + %, 1 = ~mg/L & ~%BAC, 2 = Z/Delta/Peak
#define DEFAULT_ABC_ENABLED   1   // 1 = auto-track slow clean-air baseline drift

// Auto-Zero Stabilization parameters (10s rolling window: 20 samples * 500ms)
const uint8_t  CAL_WIN_SIZE          = 20;
const uint32_t CAL_SAMPLE_MS         = 500;
const uint8_t  CAL_STABLE_HITS_REQ   = 4;      // Consecutive stable checks (2.0s) to lock
const float    CAL_MAX_SLOPE_PER_SEC = 1.8f;   // Max |drift| in ADC counts/sec (tuned from live MQ-3 data)
const float    CAL_MAX_STDDEV        = 8.5f;   // Max noise std-dev (real Nano+MQ-3 floor ~6.3 ADC)
const float    CAL_MAX_RANGE         = 28.0f;  // Max (max-min) spread in 10s window
const uint16_t CAL_MAX_WAIT_SECONDS  = 90;     // Fallback best-effort lock timeout (90s)

// Asymmetric Automatic Baseline Correction (ABC) parameters
const float    ABC_ALPHA_DOWN        = 0.025f; // Tracks residual warm-up/drop smoothly
const float    ABC_ALPHA_UP          = 0.0005f;// Very slow upward drift (only when calm)
const float    ABC_MAX_UP_RATE_CPS   = 4.0f;   // Freeze upward ABC if rising faster (ADC/s)
const uint32_t ABC_UP_QUIET_MS       = 5000;   // Must stay quiet 5s before nudging up

// Detection threshold floors (tuned from live Flying Fish MQ-3 capture: air ~13, sanitizer peak delta +295)
const float    WARN_MIN_DELTA_ADC    = 45.0f;  // ~raw 58+ -> WARNING (slow beep)
const float    ALERT_MIN_DELTA_ADC   = 110.0f; // ~raw 123+ -> ALCOHOL alarm (rapid beep)
const float    NOISE_WARN_MULT       = 6.0f;   // warn = max(WARN_MIN, noiseSigma * 6)
const float    ALERT_TO_WARN_RATIO   = 2.1f;   // alert = max(ALERT_MIN, warn * 2.1)
const float    HYSTERESIS_FRAC       = 0.18f;  // Hysteresis = 18% of threshold (min 15)
const float    RECOVERY_CLEAR_FRAC   = 0.35f;  // Leave RECOVER when below 35% of warn
const float    FULL_SCALE_DELTA_ADC  = 250.0f; // Delta shown as 100% on bar graph (peak measured ~295)
const float    CAL_SUSPECT_HIGH_ADC  = 450.0f; // Warn if auto-zero locks suspiciously high (3V3/vapor)

// MQ-3 datasheet power-law model: BrAC (mg/L) = A * (Rs / R0)^B
// Source curve: Hanwei MQ-3 / MQSensorsLib (R0 defined at 0.4 mg/L alcohol)
// Ratiometric Rs/R0 cancels RL and Nano USB Schottky diode drop automatically.
const float    MQ3_CURVE_A           = 0.3934f;
const float    MQ3_CURVE_B           = -1.504f;
const float    CLEAN_AIR_RS_R0_RATIO = 60.0f;
const float    BRAC_TO_BAC_PCT       = 0.21f;  // 2100:1 blood:breath partition ratio

// Pin assignments
const uint8_t  PIN_MQ3_AO            = A0;
const uint8_t  PIN_MQ3_DO            = 2;
const uint8_t  PIN_BUZZER            = 8;
const uint8_t  PIN_LED_OK            = 9;
const uint8_t  PIN_LED_ALERT         = 10;
const uint8_t  PIN_LED_BUILTIN       = LED_BUILTIN;

const uint8_t  BUZZER_ON_LEVEL       = BUZZER_ACTIVE_LOW ? LOW  : HIGH;
const uint8_t  BUZZER_OFF_LEVEL      = BUZZER_ACTIVE_LOW ? HIGH : LOW;

// Sampling & UI intervals
const uint8_t  BURST_SAMPLES         = 15;     // Trimmed mean over 15 fast ADC reads
const uint8_t  BURST_TRIM_EACH_SIDE  = 3;      // Drop 3 lowest + 3 highest (40% trimmed)
const float    EMA_ALPHA             = 0.25f;
const uint32_t MONITOR_SAMPLE_MS     = 150;
const uint32_t LCD_INTERVAL_MS       = 250;
const uint32_t SERIAL_INTERVAL_MS    = 1000;
// ===============================================================

hd44780_I2Cexp lcd; // Auto-detects 0x27 / 0x3F and PCF8574 pin mapping

enum SystemState : uint8_t {
  STATE_AUTO_CAL = 0,
  STATE_MONITOR
};

enum AlertLevel : uint8_t {
  LEVEL_SAFE = 0,
  LEVEL_RECOVER,
  LEVEL_WARN,
  LEVEL_ALERT
};

const uint8_t GLYPH_FULL_BAR[8] = {
  0b11111, 0b11111, 0b11111, 0b11111,
  0b11111, 0b11111, 0b11111, 0b11111
};

// System state
SystemState sysState          = STATE_AUTO_CAL;
AlertLevel  alertLevel        = LEVEL_SAFE;
uint8_t     displayMode       = DEFAULT_DISPLAY_MODE;
bool        abcEnabled        = (DEFAULT_ABC_ENABLED != 0);
bool        lcdAvailable      = false;
bool        bestEffortCal     = false;

// Timers
uint32_t    calStartMs        = 0;
uint32_t    lastCalSampleMs   = 0;
uint32_t    lastSampleMs      = 0;
uint32_t    lastLcdMs         = 0;
uint32_t    lastSerialMs      = 0;
uint32_t    quietSinceMs      = 0;
uint32_t    buzzerLastToggleMs = 0;

// Auto-Zero rolling statistics buffer
float       calWin[CAL_WIN_SIZE];
uint8_t     calIdx            = 0;
bool        calFilled         = false;
uint8_t     calStableHits     = 0;
float       winMean           = 0.0f;
float       winStd            = 0.0f;
float       winRange          = 0.0f;
float       slopePerSec       = 0.0f;

// Calibrated environment zero & adaptive thresholds
float       baselineAdc       = 0.0f;
float       noiseSigma        = 2.0f;
float       warnThreshAdc     = WARN_MIN_DELTA_ADC;
float       alertThreshAdc    = ALERT_MIN_DELTA_ADC;
float       zeroFloorMgL      = 0.0f;

// Live readings
int         rawAdc            = 0;
float       smoothAdc         = 0.0f;
float       prevSmoothAdc     = 0.0f;
float       rateOfRise        = 0.0f;
float       deltaAdc          = 0.0f;
float       rsOverR0          = CLEAN_AIR_RS_R0_RATIO;
float       estMgL            = 0.0f;
float       estBacPct         = 0.0f;
float       eventPeakDelta    = 0.0f;
float       eventPeakMgL      = 0.0f;
bool        sensorFault       = false;
bool        doTriggered       = false;
bool        buzzerOn          = false;

// ---------------- Filtering & Statistics ----------------

void insertionSortInt(int *arr, uint8_t n) {
  for (uint8_t i = 1; i < n; i++) {
    int key = arr[i];
    int8_t j = (int8_t)i - 1;
    while (j >= 0 && arr[j] > key) {
      arr[j + 1] = arr[j];
      j--;
    }
    arr[j + 1] = key;
  }
}

void insertionSortFloat(float *arr, uint8_t n) {
  for (uint8_t i = 1; i < n; i++) {
    float key = arr[i];
    int8_t j = (int8_t)i - 1;
    while (j >= 0 && arr[j] > key) {
      arr[j + 1] = arr[j];
      j--;
    }
    arr[j + 1] = key;
  }
}

int readMq3Filtered() {
  // Dummy read settles ATmega328P ADC sample-and-hold capacitor
  (void)analogRead(PIN_MQ3_AO);
  int buf[BURST_SAMPLES];
  for (uint8_t i = 0; i < BURST_SAMPLES; i++) {
    buf[i] = analogRead(PIN_MQ3_AO);
    delayMicroseconds(300);
  }
  insertionSortInt(buf, BURST_SAMPLES);

  uint32_t sum = 0;
  uint8_t count = 0;
  for (uint8_t i = BURST_TRIM_EACH_SIDE; i < (BURST_SAMPLES - BURST_TRIM_EACH_SIDE); i++) {
    sum += (uint32_t)buf[i];
    count++;
  }
  return (count > 0) ? (int)(sum / count) : buf[BURST_SAMPLES / 2];
}

float computeTrimmedMeanWindow(const float *win, uint8_t n) {
  if (n == 0) return 0.0f;
  float tmp[CAL_WIN_SIZE];
  for (uint8_t i = 0; i < n; i++) tmp[i] = win[i];
  insertionSortFloat(tmp, n);

  uint8_t trim = n / 5; // drop top/bottom 20%
  if (n <= 2) trim = 0;
  float sum = 0.0f;
  uint8_t cnt = 0;
  for (uint8_t i = trim; i < n - trim; i++) {
    sum += tmp[i];
    cnt++;
  }
  return (cnt > 0) ? (sum / (float)cnt) : tmp[n / 2];
}

void computeWindowStats() {
  const uint8_t n = CAL_WIN_SIZE;
  float sum = 0.0f;
  float minV = 1024.0f;
  float maxV = -1.0f;

  for (uint8_t i = 0; i < n; i++) {
    float v = calWin[i];
    sum += v;
    if (v < minV) minV = v;
    if (v > maxV) maxV = v;
  }
  winMean = sum / (float)n;
  winRange = maxV - minV;

  // Variance & closed-form linear regression slope over chronological order
  float varSum = 0.0f;
  float covSum = 0.0f;
  const float meanX = (float)(n - 1) * 0.5f;
  const float denomX = (float)n * ((float)n * (float)n - 1.0f) / 12.0f;

  for (uint8_t i = 0; i < n; i++) {
    // calIdx points to the oldest element when buffer is full
    float y = calWin[(calIdx + i) % n];
    float dy = y - winMean;
    varSum += dy * dy;
    covSum += ((float)i - meanX) * dy;
  }

  winStd = sqrt(varSum / (float)n);
  float slopePerSample = (denomX > 0.0f) ? (covSum / denomX) : 0.0f;
  slopePerSec = slopePerSample / ((float)CAL_SAMPLE_MS / 1000.0f);
}

// ---------------- Buzzer & LCD Helpers ----------------

void setBuzzerOutput(bool enable, uint16_t freqHz) {
#if BUZZER_IS_PASSIVE
  if (enable) {
    tone(PIN_BUZZER, freqHz);
  } else {
    noTone(PIN_BUZZER);
    digitalWrite(PIN_BUZZER, BUZZER_OFF_LEVEL);
  }
#else
  (void)freqHz;
  digitalWrite(PIN_BUZZER, enable ? BUZZER_ON_LEVEL : BUZZER_OFF_LEVEL);
#endif
  buzzerOn = enable;
}

void playShortChime(uint16_t freqHz, uint16_t durationMs) {
#if BUZZER_IS_PASSIVE
  tone(PIN_BUZZER, freqHz, durationMs);
#else
  (void)freqHz;
  digitalWrite(PIN_BUZZER, BUZZER_ON_LEVEL);
  delay(durationMs);
  digitalWrite(PIN_BUZZER, BUZZER_OFF_LEVEL);
#endif
}

void printLcdLine(uint8_t row, const char *text) {
  if (!lcdAvailable) return;
  char buf[17];
  uint8_t i = 0;
  while (i < 16 && text[i] != '\0') {
    buf[i] = text[i];
    i++;
  }
  while (i < 16) {
    buf[i] = ' ';
    i++;
  }
  buf[16] = '\0';
  lcd.setCursor(0, row);
  lcd.print(buf);
}

void printBar(uint8_t row, uint8_t startCol, uint8_t width, uint8_t pct) {
  if (!lcdAvailable) return;
  uint8_t filled = (uint16_t)pct * width / 100U;
  lcd.setCursor(startCol, row);
  for (uint8_t i = 0; i < width; i++) {
    if (i < filled) lcd.write((uint8_t)0);
    else lcd.print('-');
  }
}

// ---------------- Calibration & Estimation ----------------

void lockZeroBaseline(float zeroVal, float measuredSigma, bool wasBestEffort) {
  baselineAdc = zeroVal;
  smoothAdc = zeroVal;
  prevSmoothAdc = zeroVal;
  rateOfRise = 0.0f;
  deltaAdc = 0.0f;
  eventPeakDelta = 0.0f;
  eventPeakMgL = 0.0f;
  alertLevel = LEVEL_SAFE;
  bestEffortCal = wasBestEffort;

  // Noise-floor adaptive thresholds (prevents false alarms in noisy rooms)
  noiseSigma = (measuredSigma < 1.5f) ? 1.5f : measuredSigma;
  warnThreshAdc = max(WARN_MIN_DELTA_ADC, noiseSigma * NOISE_WARN_MULT);
  alertThreshAdc = max(ALERT_MIN_DELTA_ADC, warnThreshAdc * ALERT_TO_WARN_RATIO);

  // Subtract model's tiny clean-air baseline value so environment zero = exact 0.000 mg/L
  zeroFloorMgL = MQ3_CURVE_A * pow(CLEAN_AIR_RS_R0_RATIO, MQ3_CURVE_B);

  sysState = STATE_MONITOR;
  quietSinceMs = millis();
  lastSampleMs = millis();

  Serial.println();
  Serial.print(F("[ZERO LOCKED] base="));
  Serial.print(baselineAdc, 1);
  Serial.print(F(" noise_sd="));
  Serial.print(noiseSigma, 2);
  Serial.print(F(" warn_d="));
  Serial.print(warnThreshAdc, 1);
  Serial.print(F(" alert_d="));
  Serial.print(alertThreshAdc, 1);
  Serial.print(F(" mode="));
  Serial.println(wasBestEffort ? F("BEST_EFFORT_TIMEOUT") : F("STABLE_PLATEAU"));

  if (baselineAdc < 5.0f) {
    Serial.println(F("[NOTE] Very low baseline (<5): check MQ-3 PWR LED and 5V/AO wiring."));
  } else if (baselineAdc > CAL_SUSPECT_HIGH_ADC) {
    Serial.println(F("[WARN] Suspiciously high baseline (>450)! Check 5V (not 3V3) and fresh air."));
  }

  playShortChime(1800, 120);
  if (lcdAvailable) {
    char l2[17];
    if (baselineAdc > CAL_SUSPECT_HIGH_ADC) {
      snprintf(l2, sizeof(l2), "CHK 5V/AIR %4d", (int)(baselineAdc + 0.5f));
      printLcdLine(0, "WARN: HIGH ZERO!");
      printLcdLine(1, l2);
      delay(1600);
    } else {
      snprintf(l2, sizeof(l2), "Base:%4d -> 0! ", (int)(baselineAdc + 0.5f));
      printLcdLine(0, wasBestEffort ? "ZERO SET (MAX-T)" : "ZERO LOCKED!    ");
      printLcdLine(1, l2);
      delay(900);
    }
  }
}

void startAutoCalibration() {
  sysState = STATE_AUTO_CAL;
  alertLevel = LEVEL_SAFE;
  calIdx = 0;
  calFilled = false;
  calStableHits = 0;
  winMean = (float)rawAdc;
  winStd = 0.0f;
  winRange = 0.0f;
  slopePerSec = 0.0f;
  bestEffortCal = false;
  calStartMs = millis();
  lastCalSampleMs = 0; // capture first sample immediately
  setBuzzerOutput(false, 0);
  digitalWrite(PIN_LED_OK, LOW);
  digitalWrite(PIN_LED_ALERT, LOW);
  digitalWrite(PIN_LED_BUILTIN, LOW);

  Serial.println(F("[AUTO-ZERO] Watching sensor curve until stable (keep alcohol away)..."));
  Serial.println(F("            Send 'f' anytime to force instant zero lock."));
}

void updateAsymmetricAbc(uint32_t nowMs) {
  if (!abcEnabled || sensorFault) return;

  // 1. Sensor drifted BELOW zero baseline (typical residual warm-up tail or fresher air).
  //    Adapt downward smoothly so clean air stays nailed at 0!
  if (smoothAdc < baselineAdc) {
    baselineAdc = (1.0f - ABC_ALPHA_DOWN) * baselineAdc + ABC_ALPHA_DOWN * smoothAdc;
    quietSinceMs = nowMs;
    return;
  }

  // 2. Sensor is ABOVE zero baseline.
  //    STRICT GUARD: never adapt upward during alcohol exposure or rapid rise!
  float quietBand = min(15.0f, warnThreshAdc * 0.25f);
  bool isCalm = (alertLevel == LEVEL_SAFE) &&
                (deltaAdc <= quietBand) &&
                (rateOfRise <= ABC_MAX_UP_RATE_CPS);

  if (!isCalm) {
    quietSinceMs = nowMs;
    return;
  }

  if ((nowMs - quietSinceMs) >= ABC_UP_QUIET_MS) {
    baselineAdc = (1.0f - ABC_ALPHA_UP) * baselineAdc + ABC_ALPHA_UP * smoothAdc;
  }
}

void computeEstimates() {
  deltaAdc = smoothAdc - baselineAdc;
  if (deltaAdc < 0.0f) deltaAdc = 0.0f;
  if (deltaAdc > eventPeakDelta) eventPeakDelta = deltaAdc;

  sensorFault = (rawAdc >= 1015);

  // If still at/below calibrated environment zero, report exact zero
  if (deltaAdc < 0.5f) {
    rsOverR0 = CLEAN_AIR_RS_R0_RATIO;
    estMgL = 0.0f;
    estBacPct = 0.0f;
    return;
  }

  // Ratiometric Rs/R0 (RL and USB diode drop cancel out when VCC == Nano 5V rail)
  float adcNow = constrain(smoothAdc, 1.0f, 1022.0f);
  float adcAir = constrain(baselineAdc, 1.0f, 1022.0f);
  float rsNowNorm = (1023.0f - adcNow) / adcNow;
  float rsAirNorm = (1023.0f - adcAir) / adcAir;

  rsOverR0 = (rsAirNorm > 0.0f)
               ? (CLEAN_AIR_RS_R0_RATIO * (rsNowNorm / rsAirNorm))
               : CLEAN_AIR_RS_R0_RATIO;

  float rawMgL = MQ3_CURVE_A * pow(rsOverR0, MQ3_CURVE_B) - zeroFloorMgL;
  if (rawMgL < 0.0f || isnan(rawMgL) || isinf(rawMgL)) rawMgL = 0.0f;
  if (rawMgL > 10.0f) rawMgL = 10.0f; // MQ-3 datasheet ceiling

  estMgL = rawMgL;
  estBacPct = estMgL * BRAC_TO_BAC_PCT;
  if (estMgL > eventPeakMgL) eventPeakMgL = estMgL;
}

void updateAlertLevel(uint32_t nowMs) {
  AlertLevel prev = alertLevel;
  float warnHyst  = max(15.0f, warnThreshAdc * HYSTERESIS_FRAC);
  float alertHyst = max(20.0f, alertThreshAdc * HYSTERESIS_FRAC);
  float recovExit = warnThreshAdc * RECOVERY_CLEAR_FRAC;

  switch (alertLevel) {
    case LEVEL_SAFE:
    case LEVEL_RECOVER:
      if (deltaAdc >= alertThreshAdc) {
        alertLevel = LEVEL_ALERT;
      } else if (deltaAdc >= warnThreshAdc) {
        alertLevel = LEVEL_WARN;
      } else if (alertLevel == LEVEL_RECOVER && deltaAdc < recovExit) {
        alertLevel = LEVEL_SAFE;
      }
      break;

    case LEVEL_WARN:
      if (deltaAdc >= alertThreshAdc) {
        alertLevel = LEVEL_ALERT;
      } else if (deltaAdc < (warnThreshAdc - warnHyst)) {
        alertLevel = LEVEL_RECOVER;
      }
      break;

    case LEVEL_ALERT:
      if (deltaAdc < (alertThreshAdc - alertHyst)) {
        alertLevel = (deltaAdc >= warnThreshAdc) ? LEVEL_WARN : LEVEL_RECOVER;
      }
      break;
  }

  if (alertLevel != prev) {
    buzzerLastToggleMs = nowMs;
    if (alertLevel == LEVEL_SAFE || alertLevel == LEVEL_RECOVER) {
      setBuzzerOutput(false, 0);
    }
  }

  bool activeAlarm = (alertLevel == LEVEL_WARN || alertLevel == LEVEL_ALERT);
  digitalWrite(PIN_LED_OK, alertLevel == LEVEL_SAFE ? HIGH : LOW);
  digitalWrite(PIN_LED_ALERT, activeAlarm ? HIGH : LOW);
  digitalWrite(PIN_LED_BUILTIN, activeAlarm ? HIGH : LOW);
}

void updateBuzzerPattern(uint32_t nowMs) {
  if (sysState != STATE_MONITOR ||
      alertLevel == LEVEL_SAFE ||
      alertLevel == LEVEL_RECOVER) {
    if (buzzerOn) setBuzzerOutput(false, 0);
    return;
  }

  uint32_t onMs  = (alertLevel == LEVEL_WARN) ? 120 : 140;
  uint32_t offMs = (alertLevel == LEVEL_WARN) ? 680 : 110;
  uint16_t freq  = (alertLevel == LEVEL_WARN) ? 1200 : 2200;

  if (nowMs - buzzerLastToggleMs >= (buzzerOn ? onMs : offMs)) {
    buzzerLastToggleMs = nowMs;
    setBuzzerOutput(!buzzerOn, freq);
  }
}

void updateLcd(uint32_t nowMs) {
  if (!lcdAvailable) return;
  char line1[17];
  char line2[17];

  if (sysState == STATE_AUTO_CAL) {
    uint32_t elS = (nowMs - calStartMs) / 1000UL;
    if (!calFilled) {
      uint8_t pct = (uint8_t)(((uint16_t)calIdx * 100U) / CAL_WIN_SIZE);
      printLcdLine(0, "AUTO-ZERO INIT  ");
      lcd.setCursor(0, 1);
      lcd.print('[');
      printBar(1, 1, 10, pct);
      snprintf(line2, sizeof(line2), "]%3u%%", (unsigned)pct);
      lcd.setCursor(11, 1);
      lcd.print(line2);
    } else {
      char slopeStr[8];
      dtostrf(constrain(slopePerSec, -99.9f, 99.9f), 5, 1, slopeStr);
      snprintf(line1, sizeof(line1), "ZEROING %s/s ", slopeStr);
      printLcdLine(0, line1);

      int sdDisp = (int)constrain(winStd + 0.5f, 0.0f, 99.0f);
      snprintf(line2, sizeof(line2), "A:%4d N:%2d %3us",
               (int)(winMean + 0.5f), sdDisp, (unsigned)constrain(elS, 0UL, 999UL));
      printLcdLine(1, line2);
    }
    return;
  }

  // STATE_MONITOR
  const char *label = "SAFE   ";
  if (sensorFault) {
    label = "CHK WIR";
  } else if (alertLevel == LEVEL_ALERT) {
    label = "ALCOHOL";
  } else if (alertLevel == LEVEL_WARN) {
    label = "WARNING";
  } else if (alertLevel == LEVEL_RECOVER) {
    label = "RECOVER";
  }

  uint8_t detPct = (deltaAdc < 3.0f)
                     ? 0
                     : (uint8_t)constrain((deltaAdc * 100.0f) / FULL_SCALE_DELTA_ADC + 0.5f, 0.0f, 100.0f);
  snprintf(line1, sizeof(line1), "%s DET:%3u%%", label, (unsigned)detPct);
  printLcdLine(0, line1);

  if (displayMode == 0) {
    lcd.setCursor(0, 1);
    lcd.print('[');
    printBar(1, 1, 14, detPct);
    lcd.setCursor(15, 1);
    lcd.print(']');
  } else if (displayMode == 1) {
    char mgStr[8];
    char bacStr[8];
    dtostrf(estMgL, 4, 2, mgStr);
    dtostrf(estBacPct, 5, 3, bacStr);
    snprintf(line2, sizeof(line2), "~%smg ~%s%%", mgStr, bacStr);
    printLcdLine(1, line2);
  } else {
    snprintf(line2, sizeof(line2), "Z%4d +%3d P%4d",
             (int)(baselineAdc + 0.5f),
             (int)constrain(deltaAdc + 0.5f, 0.0f, 999.0f),
             (int)constrain(eventPeakDelta + 0.5f, 0.0f, 9999.0f));
    printLcdLine(1, line2);
  }
}

void printSerialStatus() {
  if (sysState == STATE_AUTO_CAL) {
    uint32_t elS = (millis() - calStartMs) / 1000UL;
    Serial.print(F("[AUTO-ZERO] t=")); Serial.print(elS);
    Serial.print(F("s raw="));         Serial.print(rawAdc);
    if (calFilled) {
      Serial.print(F(" mean="));       Serial.print(winMean, 1);
      Serial.print(F(" sd="));         Serial.print(winStd, 2);
      Serial.print(F(" rng="));        Serial.print(winRange, 1);
      Serial.print(F(" slope="));      Serial.print(slopePerSec, 2);
      Serial.print(F("/s hits="));     Serial.print(calStableHits);
      Serial.print('/');               Serial.print(CAL_STABLE_HITS_REQ);
    } else {
      Serial.print(F(" filling="));    Serial.print(calIdx);
      Serial.print('/');               Serial.print(CAL_WIN_SIZE);
    }
    Serial.println();
    return;
  }

  const char *stateStr = (alertLevel == LEVEL_ALERT)   ? "ALCOHOL"
                       : (alertLevel == LEVEL_WARN)    ? "WARNING"
                       : (alertLevel == LEVEL_RECOVER) ? "RECOVER"
                                                       : "SAFE";
  uint8_t detPct = (deltaAdc < 3.0f)
                     ? 0
                     : (uint8_t)constrain((deltaAdc * 100.0f) / FULL_SCALE_DELTA_ADC + 0.5f, 0.0f, 100.0f);
  Serial.print(F("state="));   Serial.print(stateStr);
  Serial.print(F(" det%="));    Serial.print(detPct);
  Serial.print(F(" raw="));    Serial.print(rawAdc);
  Serial.print(F(" ema="));    Serial.print(smoothAdc, 1);
  Serial.print(F(" zero="));   Serial.print(baselineAdc, 1);
  Serial.print(F(" d="));      Serial.print(deltaAdc, 1);
  Serial.print(F(" peak="));   Serial.print(eventPeakDelta, 1);
  Serial.print(F(" roc="));    Serial.print(rateOfRise, 1);
  Serial.print(F(" ~mgL="));   Serial.print(estMgL, 3);
  Serial.print(F(" ~BAC%="));  Serial.print(estBacPct, 3);
#if USE_DO_DIAGNOSTIC
  Serial.print(F(" DO="));     Serial.print(doTriggered ? 1 : 0);
#endif
  if (sensorFault) Serial.print(F(" [FAULT:SAT]"));
  Serial.println();
}

void printDiagnostics() {
  Serial.println(F("--- Diagnostics ---"));
  Serial.print(F("state="));      Serial.println(sysState == STATE_AUTO_CAL ? F("AUTO_CAL") : F("MONITOR"));
  Serial.print(F("zero_base="));  Serial.print(baselineAdc, 1);
  Serial.print(F(" noise_sd="));  Serial.print(noiseSigma, 2);
  Serial.print(F(" best_eff="));  Serial.println(bestEffortCal ? 1 : 0);
  Serial.print(F("warn_d="));     Serial.print(warnThreshAdc, 1);
  Serial.print(F(" alert_d="));   Serial.println(alertThreshAdc, 1);
  Serial.print(F("ABC="));        Serial.print(abcEnabled ? F("ON") : F("OFF"));
  Serial.print(F(" LCD_mode="));  Serial.println(displayMode);
  Serial.println(F("Cmds: z/c=re-zero, f=force zero, m=LCD mode, a=ABC, r=reset peak, p=beep"));
}

void handleSerialCommands() {
  while (Serial.available() > 0) {
    char cmd = (char)Serial.read();
    switch (cmd) {
      case 'z':
      case 'Z':
      case 'c':
      case 'C':
        Serial.println(F("[CMD] Restarting smart auto-zero calibration..."));
        startAutoCalibration();
        break;
      case 'f':
      case 'F': {
        int nowVal = readMq3Filtered();
        Serial.println(F("[CMD] Forcing immediate zero lock to current reading."));
        lockZeroBaseline((float)nowVal, calFilled ? winStd : 2.0f, true);
        break;
      }
      case 'm':
      case 'M':
        displayMode = (displayMode + 1) % 3;
        Serial.print(F("[CMD] LCD line 2 mode = "));
        if (displayMode == 0) Serial.println(F("Level Bar %"));
        else if (displayMode == 1) Serial.println(F("Estimated ~mg/L & ~%BAC"));
        else Serial.println(F("Zero / Delta / Peak"));
        break;
      case 'a':
      case 'A':
        abcEnabled = !abcEnabled;
        Serial.print(F("[CMD] Asymmetric ABC drift tracking = "));
        Serial.println(abcEnabled ? F("ON") : F("OFF"));
        break;
      case 'r':
      case 'R':
        eventPeakDelta = 0.0f;
        eventPeakMgL = 0.0f;
        Serial.println(F("[CMD] Session peak reset."));
        break;
      case 'p':
      case 'P':
        Serial.println(F("[CMD] Buzzer test beep."));
        playShortChime(1800, 180);
        break;
      case '?':
        printDiagnostics();
        break;
      default:
        break;
    }
  }
}

// ---------------- Arduino Entry Points ----------------

void setup() {
  Serial.begin(9600);
  pinMode(PIN_MQ3_AO, INPUT);
#if USE_DO_DIAGNOSTIC
  pinMode(PIN_MQ3_DO, INPUT);
#endif
  // Pre-load OFF level before OUTPUT mode to prevent a boot chirp on active-LOW modules
  digitalWrite(PIN_BUZZER, BUZZER_OFF_LEVEL);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_LED_OK, OUTPUT);
  pinMode(PIN_LED_ALERT, OUTPUT);
  pinMode(PIN_LED_BUILTIN, OUTPUT);
  setBuzzerOutput(false, 0);

  Serial.println();
  Serial.println(F("=== Smart Alcohol Detector (Nano + Flying Fish MQ-3) ==="));
  Serial.println(F("NOTICE: Hobby/educational prototype ONLY. Not legal/medical grade."));
  Serial.println(F("Cmds: z=re-zero, f=force zero, m=LCD mode, a=ABC, r=reset peak, p=beep, ?=info"));

  int lcdStatus = lcd.begin(16, 2);
  if (lcdStatus != 0) {
    lcdAvailable = false;
    Serial.print(F("[WARN] I2C LCD not detected! hd44780 status="));
    Serial.println(lcdStatus);
  } else {
    lcdAvailable = true;
    lcd.createChar(0, (uint8_t *)GLYPH_FULL_BAR);
    lcd.backlight();
    printLcdLine(0, "Alcohol Detector");
    printLcdLine(1, "Smart Auto-Zero ");
    delay(900);
  }

  rawAdc = readMq3Filtered();
  smoothAdc = (float)rawAdc;
  prevSmoothAdc = smoothAdc;
  startAutoCalibration();
}

void loop() {
  uint32_t nowMs = millis();
  handleSerialCommands();

  if (sysState == STATE_AUTO_CAL) {
    if (nowMs - lastCalSampleMs >= CAL_SAMPLE_MS) {
      lastCalSampleMs = nowMs;
      rawAdc = readMq3Filtered();
      smoothAdc = (float)rawAdc;

      calWin[calIdx] = smoothAdc;
      calIdx++;
      if (calIdx >= CAL_WIN_SIZE) {
        calIdx = 0;
        calFilled = true;
      }

      if (calFilled) {
        computeWindowStats();
        bool isFlat = (fabs(slopePerSec) <= CAL_MAX_SLOPE_PER_SEC) &&
                      (winStd <= CAL_MAX_STDDEV) &&
                      (winRange <= CAL_MAX_RANGE);

        if (isFlat) {
          calStableHits++;
          if (calStableHits >= CAL_STABLE_HITS_REQ) {
            float stableZero = computeTrimmedMeanWindow(calWin, CAL_WIN_SIZE);
            lockZeroBaseline(stableZero, winStd, false);
          }
        } else {
          calStableHits = 0;
        }

        if (sysState == STATE_AUTO_CAL &&
            (nowMs - calStartMs) >= ((uint32_t)CAL_MAX_WAIT_SECONDS * 1000UL)) {
          float bestZero = computeTrimmedMeanWindow(calWin, CAL_WIN_SIZE);
          lockZeroBaseline(bestZero, winStd, true);
        }
      }
    }
  } else {
    if (nowMs - lastSampleMs >= MONITOR_SAMPLE_MS) {
      lastSampleMs = nowMs;
      rawAdc = readMq3Filtered();
      prevSmoothAdc = smoothAdc;
      smoothAdc = (EMA_ALPHA * (float)rawAdc) + ((1.0f - EMA_ALPHA) * smoothAdc);

      float instRate = (smoothAdc - prevSmoothAdc) / ((float)MONITOR_SAMPLE_MS / 1000.0f);
      rateOfRise = (0.30f * instRate) + (0.70f * rateOfRise);

#if USE_DO_DIAGNOSTIC
      doTriggered = (digitalRead(PIN_MQ3_DO) == LOW);
#endif
      updateAsymmetricAbc(nowMs);
      computeEstimates();
      updateAlertLevel(nowMs);
    }
  }

  updateBuzzerPattern(nowMs);

  if (nowMs - lastLcdMs >= LCD_INTERVAL_MS) {
    lastLcdMs = nowMs;
    updateLcd(nowMs);
  }

  if (nowMs - lastSerialMs >= SERIAL_INTERVAL_MS) {
    lastSerialMs = nowMs;
    printSerialStatus();
  }
}
