# Parts & Readiness Checklist

## Already Have (Mentioned by You)
- [x] **Arduino Nano** (ATmega328P, classic 30-pin)
- [x] **Flying Fish MQ-3** Alcohol Sensor Module (4-pin: `VCC`, `GND`, `DO`, `AO`)
- [x] **16x2 LCD** — verify: **4-pin I2C backpack** *(easy)* OR **16 bare pins** *(needs pot + extra wires)*
- [x] **Buzzer** — verify: **passive** (exposed green PCB underneath) OR **active** (sealed black bottom)

## Supporting Parts Needed
- [ ] **Mini-USB *data* cable** (many cheap cables are charge-only and won't show a COM port!)
- [ ] **Breadboard** (half-size or full-size)
- [ ] **Jumper wires** (Male-to-Female for MQ-3/I2C LCD headers, plus Male-to-Male for breadboard)
- [ ] **Small Phillips / flathead screwdriver** (to adjust LCD contrast pot & MQ-3 blue trimpot)
- [ ] **Stable 5V power source** — PC USB works for testing; a **5V 1A–2A USB wall adapter or power bank** is better for steady MQ-3 heater voltage

## Recommended Extras (Cheap & Useful)
- [ ] **100 µF electrolytic capacitor** (10V or 16V) — placed across MQ-3 `VCC`–`GND` to eliminate flicker/resets
- [ ] **100–220 Ω resistor** — in series with passive buzzer to protect Nano `D8`
- [ ] **1× Green LED + 1× Red LED + 2× 220–330 Ω resistors** — optional visual indicators on `D9` / `D10`
- [ ] **Only if using a 16-pin *non-I2C* LCD:** 1× `10 kΩ` potentiometer + 1× `220 Ω` resistor
- [ ] **Only if buzzer draws > 25 mA:** 1× `2N2222`/`BC547` NPN transistor + 1× `1 kΩ` resistor + 1× `1N4148`/`1N4007` diode
- [ ] **Safe test item:** Cotton swab / tissue + small amount of **hand sanitizer or rubbing alcohol** (hold 5–10 cm away — *never* touch liquid to the sensor mesh!)
- [ ] **Optional enclosure** (project box with ventilation holes right over the MQ-3 mesh cap — do NOT seal the sensor inside an airtight box!)
