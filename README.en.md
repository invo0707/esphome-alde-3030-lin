# Alde Compact 3030 – LIN interface with ESPHome

*[Deutsche Version](README.md)*

Read and control an **Alde Compact 3030** (hydronic heater in motorhomes/caravans) via the **yellow RJ12 socket** on the Alde control panel – using an ESP32, a LIN transceiver module and ESPHome. Works standalone (no internet needed) and integrates with Home Assistant.

> ⚠️ **Disclaimer:** The Alde is a **gas heater**. This is a private project, not affiliated with Alde, provided without any warranty. Use at your own risk. The heater's safety functions are not bypassed – only commands that the Alde control panel or Alde accessories send are used.

## What works (tested on a Compact 3030, non-"Plus", 12/2026)

| Function | Status |
|---|---|
| Room temperature zone 1, setpoint zone 1 | ✅ read, verified against the panel |
| Gas selected, electric 0–3 kW, hot water off/on/boost | ✅ read |
| Alde switched on, pump, mains power (shore power), fault | ✅ read |
| **Alde on/off** | ✅ controlled (display and pump turn off, LIN keeps answering) |
| **Setpoint** 5–30 °C (0.5 steps) | ✅ controlled |
| **Gas** on/off, **electric** 0–3 kW, **hot water** off/on/boost | ✅ controlled |
| Zone 2, outdoor temperature | only if sensors are installed (not in ours) |
| Clock, timer programs, menu options (e.g. pump mode) | ❌ not via LIN (handled by the panel) |

Every change is confirmed: the ESP resends the control block until the Alde reports the new value in its info block (usually first try, ~1 s; gives up after 30 s). The result is shown in the text sensor "Steuerung".

## Parts

| Part | Note |
|---|---|
| ESP32 DevKit (e.g. ESP32 DevKitC V4) | ESPHome with ESP-IDF |
| LIN transceiver module with **TJA1021** and screw terminals (e.g. "FST T151") | terminals TX, RX, SLP, GND / 12V, INH, LIN, GND |
| Schottky diode **1N5819** | protects the ESP input (module pulls RX to ~4.5 V) |
| RJ12 cable (6P6C) with open ends / pin header | into the **yellow** socket of the Alde panel |
| 12 V supply with fuse (1–2 A) | powers the LIN module |
| 5 V supply for the ESP | USB power supply or 12→5 V converter |

Optional: 10 kΩ from GPIO16 to 3V3 (cleaner edges) – not needed in our setup.

## Wiring

```
ESP32                    LIN module (TJA1021)             Alde (yellow RJ12 socket)
GPIO17 (TX) ───────────► TXD input
GPIO16 (RX) ◄──|◄────── RXD output       (diode 1N5819, ring/cathode towards module)
3V3 ───────────────────► SLP
GND ───────────────────► GND             LIN ◄───────────── pin 4 (LIN)
                                          GND ◄───────────── pin 2 (ground) + vehicle ground
                                          12V ◄───────────── vehicle +12 V via fuse
                                          INH ─┐
                                          LIN ─┘ bridge (master pull-up, the ESP is master)
```

- **Measure before connecting:** plug the RJ12 cable into the yellow socket and measure every wire against vehicle ground. Expected: LIN approx. 10–12 V, ground ≈ 0 V, other wires 0 V. (Wire colours vary between cables.)
- A common ground between ESP, module and vehicle is required. **Never connect 12 V to the ESP.**
- Power-up order: ESP (5 V) first, then 12 V to the module.
- **Only one LIN master on the bus!** If another device already acts as master (e.g. an ONDA gateway ICL12), keep the switch "Abfrage aktiv" **off** (listen only) and leave out the INH-LIN bridge. The sensor "Anderer Master am Bus" indicates this.

## Installation

1. Copy `alde_lin.h` and `alde-3030.yaml` into your ESPHome folder (e.g. `/config/esphome/`).
2. Use `secrets.example.yaml` as a template for your own entries in `secrets.yaml`.
3. For a **Compact 3020** or **3030 Plus**, adjust the registration ID in `alde_lin.h` (`ANMELDUNG`, second-to-last byte: `01` = 3020, `02` = 3030, `03` = 3030 Plus) – only the 3030 has been tested.
4. Compile and flash (first time via USB, then over the air).
5. The switch **"Abfrage aktiv"** (polling active) is **on** by default. For a first test you may switch it off (listen only).

## Important: control frames reset the pump to "Auto"

Tested 18 Dec 2026: **every control frame (0x1A) sent by the ESP** – setpoint, gas, electric, water or on/off – switches the panel's pump mode from "continuous" back to **"Auto"**. This happens regardless of byte 5 bit 7 or bytes 6/7 (both tested). Set at the panel itself, "continuous" survives switching off and on.

If you use a second heat source (e.g. a diesel heater) through the Alde circuit and need the pump on "continuous", do **not** control the Alde via LIN in that mode – only read it (watch the pump bit, byte 5 bit 7).

For reference: on the **red** bus (panel ↔ heater, 9600 baud, listen only!) the panel sends ID 0x03 byte 0 = `40` while the pump runs (otherwise `00`).

## Troubleshooting

- **"LIN-Diagnose" shows "nichts empfangen (auch kein Echo)"** (nothing received, not even the echo): the module echoes every byte back – if not even the echo arrives, the problem is between ESP and module (not the Alde).
  - Measure at the module: 12V ≈ supply voltage, SLP ≈ 3.3 V, LIN ≈ 10–12 V, INH ≈ 12 V (transceiver awake).
  - **Button "LIN-Pegeltest"** (level test): sends zeros for 20 s. If the LIN voltage drops noticeably (multimeter), the module drives the bus. If the module's TX input fluctuates but LIN stays at ~12 V, the signal does not reach the transceiver.
  - **Tip:** on some modules TX/RX are labelled from the module's point of view. If all voltages are fine and there is still no echo, **try swapping TX and RX at the module** (this was necessary for our unit).
- **Echo arrives but no answer from the Alde:** check the INH-LIN bridge (master pull-up), pin 4 / pin 2 at the yellow socket, keep the panel switched on.
- Without a master the bus is silent – the Alde never sends on its own, it only answers.

## Protocol (short)

- LIN 19200 baud, checksum "enhanced" in our case (detected automatically).
- After start, register once like the Alde Smart Control: diagnostic frame ID `0x3C`, data `10 06 B2 00 DE 41 02 00` (classic checksum).
- Poll the **info block** ID `0x1B` every 500 ms (8 byte answer).
- Send the **control block** ID `0x1A` (8 bytes) only on change, alternating with polling, until confirmed.

### Info block 0x1B

| Byte | Meaning |
|---|---|
| 0 | room zone 1 = raw × 0.5 − 42 °C |
| 1 | room zone 2 (0xFE = no zone 2) |
| 2 | outdoor = raw × 0.5 − 42 °C (0xFD = no sensor) |
| 3 | bits 0–5 setpoint zone 1 = raw × 0.5 + 5 °C · bit 6 gas selected · bit 7 "gas valve open" (never set in our tests, unconfirmed) |
| 4 | bits 0–5 setpoint zone 2 · bits 6–7 electric 0–3 kW |
| 5 | bit 0 Alde switched on · bit 1 burner / heat demand (meaning not yet clear – also toggles with gas off) · bit 2 fault · bits 3–4 hot water (0 off, 1 on, 2 boost) · bit 5 mains power · bit 7 pump |
| 6–7 | always 00 so far |

Temperature values 0xFB–0xFF = invalid.

### Control block 0x1A

`[0..2] = 00` · `[3] = setpoint1 | gas<<6` · `[4] = setpoint2 | electric<<6` · `[5] = on | hotwater<<3 | (bit 6 as in info block)` · `[6..7] = FF`. Values that should not change are taken from the last info block so settings made on the panel are kept.

## Entity names (German → English)

| ESPHome name | Meaning |
|---|---|
| Alde | Alde on/off (switch) |
| Solltemperatur / Soll Zone 1 | setpoint |
| Gas / Gas gewaehlt | gas on/off / gas selected |
| Elektro-Stufe / Elektro | electric stage |
| Warmwasser-Modus / Warmwasser | hot water mode |
| Raum Zone 1/2, Aussentemperatur | room zone 1/2, outdoor temperature |
| Alde eingeschaltet, Heizt, Brenner laeuft | switched on, heating, burner/heat demand |
| Pumpe, Landstrom, Stoerung | pump, mains power, fault |
| Verbunden, Anderer Master am Bus | connected, other master on bus |
| Abfrage aktiv | polling active (off = listen only) |
| Steuerung, LIN-Diagnose, Rohdaten, Pruefsumme | control status, LIN diagnostics, raw data, checksum type |
| LIN-Pegeltest, Neustart | level test, restart |

## Sources and thanks

The protocol knowledge comes from these projects (no code was copied; this implementation is independent):

- [daviddootson/alde_3030_plus](https://github.com/daviddootson/alde_3030_plus) (MIT)
- [holdestmade/esphome-alde-3020](https://github.com/holdestmade/esphome-alde-3020) (MIT)
- [cyclemat/simple-open-camper](https://github.com/cyclemat/simple-open-camper) (PolyForm Noncommercial) – protocol compilation

## License

MIT – see [LICENSE](LICENSE).
