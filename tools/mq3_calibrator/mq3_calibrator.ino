/*
 * MQ-3 Flying Fish Calibrator & CSV Logger — Arduino Nano
 * --------------------------------------------------------
 * Use this sketch to:
 *   1. Watch your sensor warm up until baseline ADC stops drifting down.
 *   2. Measure your exact clean-air baseline (min / avg).
 *   3. Hold alcohol vapor (e.g. cotton swab with hand sanitizer, 5-10 cm away)
 *      near the mesh and record the peak ADC and delta!
 *   4. Test whether your blue onboard trimpot trips DO (D2, active-LOW).
 *
 * Plug the measured WARN_DELTA_ADC and ALERT_DELTA_ADC into
 * alcohol_detector_i2c.ino (recommended: WARN ~ 30% of peak, ALERT ~ 60% of peak).
 *
 * Serial Monitor: 9600 baud (CSV header printed at boot)
 * Commands:
 *   r = reset min/max/avg trackers after warm-up
 */

#include <Arduino.h>

const uint8_t PIN_MQ3_AO = A0;
const uint8_t PIN_MQ3_DO = 2;
const float   VREF_NOMINAL = 4.70f; // Typical Nano USB 5V rail after Schottky diode

uint32_t sampleCount = 0;
int      minAdc = 1023;
int      maxAdc = 0;
uint32_t sumAdc = 0;
uint32_t lastPrintMs = 0;

int readAvg16() {
  (void)analogRead(PIN_MQ3_AO);
  uint32_t s = 0;
  for (uint8_t i = 0; i < 16; i++) s += analogRead(PIN_MQ3_AO);
  return (int)(s / 16);
}

void resetStats() {
  sampleCount = 0;
  minAdc = 1023;
  maxAdc = 0;
  sumAdc = 0;
  Serial.println(F("# Stats reset."));
}

void setup() {
  Serial.begin(9600);
  pinMode(PIN_MQ3_AO, INPUT);
  pinMode(PIN_MQ3_DO, INPUT);
  delay(400);
  Serial.println(F("# MQ-3 Flying Fish Calibrator (send 'r' to reset min/max/avg)"));
  Serial.println(F("# Note: V_est assumes ~4.70V USB Nano rail; Rs/R0 ignores exact Vref."));
  Serial.println(F("uptime_s,raw_adc,v_est,min_adc,avg_adc,max_adc,delta_from_min,do_trig"));
}

void loop() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == 'r' || c == 'R') resetStats();
  }

  uint32_t nowMs = millis();
  if (nowMs - lastPrintMs >= 1000) {
    lastPrintMs = nowMs;
    int adc = readAvg16();
    bool doTrig = (digitalRead(PIN_MQ3_DO) == LOW);

    if (adc < minAdc) minAdc = adc;
    if (adc > maxAdc) maxAdc = adc;
    sumAdc += (uint32_t)adc;
    sampleCount++;

    float avg = (float)sumAdc / (float)sampleCount;
    float vEst = ((float)adc / 1023.0f) * VREF_NOMINAL;

    Serial.print(nowMs / 1000UL);
    Serial.print(',');
    Serial.print(adc);
    Serial.print(',');
    Serial.print(vEst, 3);
    Serial.print(',');
    Serial.print(minAdc);
    Serial.print(',');
    Serial.print(avg, 1);
    Serial.print(',');
    Serial.print(maxAdc);
    Serial.print(',');
    Serial.print(adc - minAdc);
    Serial.print(',');
    Serial.println(doTrig ? 1 : 0);
  }
}
