/*
 * Alcohol Detector (Fallback) — Parallel 16-pin 16x2 LCD (NO I2C backpack)
 * ------------------------------------------------------------------------
 * Use this sketch if your 16x2 LCD has 16 bare header pins instead of a
 * 4-pin I2C backpack (VCC, GND, SDA, SCL). Uses `hd44780_pinIO` (same
 * `hd44780` library as the I2C sketch, faster & avoids OneDrive issues
 * with the separate LiquidCrystal library).
 *
 * SAFETY NOTICE:
 *   Educational / hobby prototype ONLY. NOT for legal, driving, or medical use.
 *
 * Wiring (Arduino Nano ATmega328P):
 *   MQ-3 VCC -> 5V    |  MQ-3 GND -> GND   |  MQ-3 AO -> A0   |  MQ-3 DO -> D2
 * (opt) Buzzer + -> D8    |  Buzzer - -> GND   |  Built-in LED -> D13 LCD 1
 * (VSS) -> GND LCD 2 (VDD) -> 5V LCD 3 (VO)  -> Middle wiper of 10k
 * potentiometer (ends to 5V and GND) LCD 4 (RS)  -> D12 LCD 5 (RW)  -> GND LCD
 * 6 (E)   -> D11 LCD 11 (D4) -> D5 LCD 12 (D5) -> D4 LCD 13 (D6) -> D3 LCD 14
 * (D7) -> D6 LCD 15 (A)  -> 5V through 220 ohm resistor (backlight anode) LCD
 * 16 (K)  -> GND (backlight cathode)
 */

#include <Arduino.h>
#include <hd44780.h>
#include <hd44780ioClass/hd44780_pinIO.h>
#include <math.h>

// ===================== USER CONFIGURATION =====================
#define BUZZER_IS_PASSIVE 1 // 1 = passive (tone), 0 = active (HIGH/LOW)

const uint16_t WARMUP_SECONDS = 60;
const float WARN_DELTA_ADC = 70.0f;
const float ALERT_DELTA_ADC = 160.0f;
const float HYSTERESIS_ADC = 25.0f;
const float FULL_SCALE_DELTA_ADC = 300.0f;

const float MQ3_CURVE_A = 0.3934f;
const float MQ3_CURVE_B = -1.504f;
const float CLEAN_AIR_RS_R0_RATIO = 60.0f;
const float BRAC_TO_BAC_PCT = 0.21f;

const uint8_t PIN_MQ3_AO = A0;
const uint8_t PIN_MQ3_DO = 2;
const uint8_t PIN_BUZZER = 8;
const uint8_t PIN_LED_BUILTIN = LED_BUILTIN;

const uint8_t ADC_OVERSAMPLES = 16;
const float EMA_ALPHA = 0.20f;
const uint32_t SAMPLE_INTERVAL_MS = 150;
const uint32_t LCD_INTERVAL_MS = 250;
const uint32_t SERIAL_INTERVAL_MS = 1000;
const uint16_t CALIBRATION_SAMPLES = 30;
// ===============================================================

hd44780_pinIO lcd(12, 11, 5, 4, 3, 6);

enum SystemState : uint8_t { STATE_WARMUP, STATE_CALIBRATING, STATE_MONITOR };
enum AlertLevel : uint8_t { LEVEL_SAFE, LEVEL_WARN, LEVEL_ALERT };

const uint8_t GLYPH_FULL_BAR[8] = {0b11111, 0b11111, 0b11111, 0b11111,
                                   0b11111, 0b11111, 0b11111, 0b11111};

SystemState sysState = STATE_WARMUP;
AlertLevel alertLevel = LEVEL_SAFE;
uint8_t displayMode = 0;

uint32_t warmupStartMs = 0, lastSampleMs = 0, lastLcdMs = 0, lastSerialMs = 0;
uint16_t calCount = 0;
float calSum = 0.0f, baselineAdc = 0.0f;
int rawAdc = 0;
float smoothAdc = 0.0f, deltaAdc = 0.0f, rsOverR0 = CLEAN_AIR_RS_R0_RATIO;
float estMgL = 0.0f, estBacPct = 0.0f;
bool sensorFault = false, buzzerOn = false;
uint32_t buzzerLastToggleMs = 0;

int readMq3Averaged() {
  (void)analogRead(PIN_MQ3_AO);
  uint32_t sum = 0;
  for (uint8_t i = 0; i < ADC_OVERSAMPLES; i++)
    sum += analogRead(PIN_MQ3_AO);
  return (int)(sum / ADC_OVERSAMPLES);
}

void setBuzzerOutput(bool enable, uint16_t freqHz) {
#if BUZZER_IS_PASSIVE
  if (enable)
    tone(PIN_BUZZER, freqHz);
  else
    noTone(PIN_BUZZER);
#else
  (void)freqHz;
  digitalWrite(PIN_BUZZER, enable ? HIGH : LOW);
#endif
  buzzerOn = enable;
}

void printLcdLine(uint8_t row, const char *text) {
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
  uint8_t filled = (uint16_t)pct * width / 100U;
  lcd.setCursor(startCol, row);
  for (uint8_t i = 0; i < width; i++) {
    if (i < filled)
      lcd.write((uint8_t)0);
    else
      lcd.print('-');
  }
}

void startCalibration() {
  sysState = STATE_CALIBRATING;
  calCount = 0;
  calSum = 0.0f;
  alertLevel = LEVEL_SAFE;
  setBuzzerOutput(false, 0);
  printLcdLine(0, "Calibrating Air ");
  printLcdLine(1, "Keep Sensor Free");
}

void setup() {
  Serial.begin(9600);
  pinMode(PIN_MQ3_AO, INPUT);
  pinMode(PIN_MQ3_DO, INPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_LED_BUILTIN, OUTPUT);
  setBuzzerOutput(false, 0);

  lcd.begin(16, 2);
  lcd.createChar(0, (uint8_t *)GLYPH_FULL_BAR);
  printLcdLine(0, "Alcohol Detector");
  printLcdLine(1, "Parallel LCD MQ3");
  delay(1200);

  rawAdc = readMq3Averaged();
  smoothAdc = (float)rawAdc;
  warmupStartMs = millis();
  Serial.println(
      F("Alcohol Detector (Parallel LCD) — s=skip warmup, c=recal, m=mode"));
}

void loop() {
  uint32_t nowMs = millis();

  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if ((c == 's' || c == 'S') && sysState == STATE_WARMUP)
      startCalibration();
    else if (c == 'c' || c == 'C')
      startCalibration();
    else if (c == 'm' || c == 'M')
      displayMode = 1 - displayMode;
  }

  if (nowMs - lastSampleMs >= SAMPLE_INTERVAL_MS) {
    lastSampleMs = nowMs;
    rawAdc = readMq3Averaged();
    smoothAdc = (EMA_ALPHA * (float)rawAdc) + ((1.0f - EMA_ALPHA) * smoothAdc);

    if (sysState == STATE_WARMUP) {
      if ((nowMs - warmupStartMs) >= ((uint32_t)WARMUP_SECONDS * 1000UL))
        startCalibration();
    } else if (sysState == STATE_CALIBRATING) {
      calSum += (float)rawAdc;
      if (++calCount >= CALIBRATION_SAMPLES) {
        baselineAdc = calSum / (float)CALIBRATION_SAMPLES;
        smoothAdc = baselineAdc;
        sysState = STATE_MONITOR;
        Serial.print(F("baseline_adc="));
        Serial.println(baselineAdc, 1);
      }
    } else {
      deltaAdc = smoothAdc - baselineAdc;
      if (deltaAdc < 0.0f)
        deltaAdc = 0.0f;
      sensorFault = (rawAdc >= 1015);

      float adcNow = constrain(smoothAdc, 1.0f, 1022.0f);
      float adcAir = constrain(baselineAdc, 1.0f, 1022.0f);
      rsOverR0 = CLEAN_AIR_RS_R0_RATIO * (((1023.0f - adcNow) / adcNow) /
                                          ((1023.0f - adcAir) / adcAir));
      float conc = MQ3_CURVE_A * pow(rsOverR0, MQ3_CURVE_B);
      estMgL = (conc < 0.0f || isnan(conc) || isinf(conc))
                   ? 0.0f
                   : (conc > 10.0f ? 10.0f : conc);
      estBacPct = estMgL * BRAC_TO_BAC_PCT;

      if (alertLevel == LEVEL_SAFE) {
        if (deltaAdc >= ALERT_DELTA_ADC) {
          alertLevel = LEVEL_ALERT;
          buzzerLastToggleMs = nowMs;
        } else if (deltaAdc >= WARN_DELTA_ADC) {
          alertLevel = LEVEL_WARN;
          buzzerLastToggleMs = nowMs;
        }
      } else if (alertLevel == LEVEL_WARN) {
        if (deltaAdc >= ALERT_DELTA_ADC) {
          alertLevel = LEVEL_ALERT;
          buzzerLastToggleMs = nowMs;
        } else if (deltaAdc < WARN_DELTA_ADC - HYSTERESIS_ADC)
          alertLevel = LEVEL_SAFE;
      } else if (deltaAdc < ALERT_DELTA_ADC - HYSTERESIS_ADC) {
        alertLevel = (deltaAdc >= WARN_DELTA_ADC) ? LEVEL_WARN : LEVEL_SAFE;
      }
      digitalWrite(PIN_LED_BUILTIN, alertLevel != LEVEL_SAFE ? HIGH : LOW);
    }
  }

  if (sysState != STATE_MONITOR || alertLevel == LEVEL_SAFE) {
    if (buzzerOn)
      setBuzzerOutput(false, 0);
  } else {
    uint32_t onMs = (alertLevel == LEVEL_WARN) ? 120 : 140;
    uint32_t offMs = (alertLevel == LEVEL_WARN) ? 680 : 110;
    uint16_t freq = (alertLevel == LEVEL_WARN) ? 1200 : 2200;
    if (nowMs - buzzerLastToggleMs >= (buzzerOn ? onMs : offMs)) {
      buzzerLastToggleMs = nowMs;
      setBuzzerOutput(!buzzerOn, freq);
    }
  }

  if (nowMs - lastLcdMs >= LCD_INTERVAL_MS) {
    lastLcdMs = nowMs;
    char l1[17], l2[17];
    if (sysState == STATE_WARMUP) {
      uint32_t el = (nowMs - warmupStartMs) / 1000UL;
      uint32_t rem = (el < WARMUP_SECONDS) ? (WARMUP_SECONDS - el) : 0;
      uint8_t pct = (uint8_t)constrain(
          (el * 100UL) / (WARMUP_SECONDS ? WARMUP_SECONDS : 1), 0UL, 100UL);
      snprintf(l1, sizeof(l1), "Warming Up %3lus ", (unsigned long)rem);
      printLcdLine(0, l1);
      lcd.setCursor(0, 1);
      lcd.print('[');
      printBar(1, 1, 10, pct);
      snprintf(l2, sizeof(l2), "]%3u%%", (unsigned)pct);
      lcd.setCursor(11, 1);
      lcd.print(l2);
    } else if (sysState == STATE_CALIBRATING) {
      uint8_t pct = (uint8_t)((uint32_t)calCount * 100U / CALIBRATION_SAMPLES);
      printLcdLine(0, "Calibrating Air ");
      lcd.setCursor(0, 1);
      lcd.print('[');
      printBar(1, 1, 10, pct);
      snprintf(l2, sizeof(l2), "]%3u%%", (unsigned)pct);
      lcd.setCursor(11, 1);
      lcd.print(l2);
    } else {
      const char *lbl =
          sensorFault
              ? "CHK WIR"
              : (alertLevel == LEVEL_ALERT
                     ? "ALCOHOL"
                     : (alertLevel == LEVEL_WARN ? "WARNING" : "SAFE   "));
      snprintf(l1, sizeof(l1), "%s RAW:%4d", lbl, (int)(smoothAdc + 0.5f));
      printLcdLine(0, l1);
      if (displayMode == 0) {
        uint8_t pct = (uint8_t)constrain(
            (deltaAdc * 100.0f) / FULL_SCALE_DELTA_ADC, 0.0f, 100.0f);
        lcd.setCursor(0, 1);
        lcd.print('[');
        printBar(1, 1, 10, pct);
        snprintf(l2, sizeof(l2), "]%3u%%", (unsigned)pct);
        lcd.setCursor(11, 1);
        lcd.print(l2);
      } else {
        char mgStr[8], bacStr[8];
        dtostrf(estMgL, 4, 2, mgStr);
        dtostrf(estBacPct, 5, 3, bacStr);
        snprintf(l2, sizeof(l2), "~%smg ~%s%%", mgStr, bacStr);
        printLcdLine(1, l2);
      }
    }
  }

  if (nowMs - lastSerialMs >= SERIAL_INTERVAL_MS) {
    lastSerialMs = nowMs;
    Serial.print(F("raw="));
    Serial.print(rawAdc);
    Serial.print(F(" base="));
    Serial.print(baselineAdc, 1);
    Serial.print(F(" delta="));
    Serial.print(deltaAdc, 1);
    Serial.print(F(" ~mgL="));
    Serial.println(estMgL, 3);
  }
}
