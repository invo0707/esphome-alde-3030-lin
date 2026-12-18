# Alde Compact 3030 – LIN-Anbindung mit ESPHome

*[English version](README.en.md)*

Lesen und Steuern einer **Alde Compact 3030** (Warmwasserheizung in Wohnmobilen/Caravans) über die **gelbe RJ12-Buchse** am Alde-Bedienteil – mit einem ESP32, einem LIN-Transceiver-Modul und ESPHome. Funktioniert eigenständig (ohne Internet) und lässt sich in Home Assistant einbinden.

> ⚠️ **Haftungsausschluss:** Die Alde ist eine **Gasheizung**. Dieses Projekt ist privat, nicht mit Alde verbunden und ohne jede Gewähr. Nutzung auf eigene Gefahr. Die Sicherheitseinrichtungen der Heizung werden nicht umgangen – es werden nur Befehle gesendet, die auch das Bedienteil bzw. Zubehör von Alde sendet.

## Was funktioniert (getestet an einer Compact 3030 ohne „Plus", 12/2026)

| Funktion | Status |
|---|---|
| Raumtemperatur Zone 1, Soll Zone 1 | ✅ gelesen, mit Bedienteil verglichen |
| Gas gewählt, Elektro 0–3 kW, Warmwasser aus/an/Boost | ✅ gelesen |
| Alde eingeschaltet, Pumpe, Landstrom, Störung | ✅ gelesen |
| **Alde ein/aus** | ✅ gesteuert (Display und Pumpe gehen aus, LIN antwortet weiter) |
| **Solltemperatur** 5–30 °C (0,5er Schritte) | ✅ gesteuert |
| **Gas** an/aus, **Elektro** 0–3 kW, **Warmwasser** aus/an/Boost | ✅ gesteuert |
| Zone 2, Außentemperatur | nur wenn Fühler vorhanden (bei uns nicht) |
| Uhrzeit, Zeitprogramme, Menü-Optionen (z. B. Pumpenmodus) | ❌ nicht über LIN (Funktion des Bedienteils) |

Jede Änderung wird bestätigt übernommen: Der ESP sendet den Steuerblock so lange, bis die Alde den neuen Wert in ihrem Infoblock meldet (meist 1. Versuch, ~1 s; Abbruch nach 30 s). Das Ergebnis steht im Text-Sensor „Steuerung".

## Teile

| Teil | Hinweis |
|---|---|
| ESP32 DevKit (z. B. ESP32 DevKitC V4) | ESPHome mit ESP-IDF |
| LIN-Transceiver-Modul mit **TJA1021** und Schraubklemmen (z. B. „FST T151") | Anschlüsse TX, RX, SLP, GND / 12V, INH, LIN, GND |
| Schottky-Diode **1N5819** | schützt den ESP-Eingang (Modul zieht RX auf ~4,5 V) |
| RJ12-Kabel (6P6C) mit offenen Enden / Stiftleiste | in die **gelbe** Buchse am Alde-Bedienteil |
| 12-V-Zuleitung mit Sicherung (1–2 A) | Versorgung des LIN-Moduls |
| 5-V-Versorgung für den ESP | USB-Netzteil oder 12→5-V-Wandler |

Optional: 10 kΩ von GPIO16 nach 3V3 (sauberere Flanken) – bei uns nicht nötig.

## Verdrahtung

```
ESP32                    LIN-Modul (TJA1021)              Alde (gelbe RJ12-Buchse)
GPIO17 (TX) ───────────► TXD-Eingang
GPIO16 (RX) ◄──|◄────── RXD-Ausgang      (Diode 1N5819, Ring/Kathode zum Modul)
3V3 ───────────────────► SLP
GND ───────────────────► GND             LIN ◄───────────── Pin 4 (LIN)
                                          GND ◄───────────── Pin 2 (Masse) + Bordnetz-Minus
                                          12V ◄───────────── Bordnetz +12 V über Sicherung
                                          INH ─┐
                                          LIN ─┘ Brücke (Master-Pull-up, weil der ESP Master ist)
```

- **Vor dem Anklemmen messen:** RJ12-Kabel in die gelbe Buchse, jede Ader gegen Fahrzeugmasse messen. Erwartet: LIN ca. 10–12 V, Masse ≈ 0 V, übrige Adern 0 V. (Aderfarben sind je nach Kabel unterschiedlich.)
- Gemeinsame Masse von ESP, Modul und Fahrzeug ist Pflicht. **Niemals 12 V an den ESP.**
- Reihenfolge beim Einschalten: erst ESP (5 V), dann 12 V am Modul.
- **Nur ein LIN-Master am Bus!** Hängt bereits ein anderes Gerät als Master an der Alde (z. B. ein ONDA-Gateway ICL12), den Schalter „Abfrage aktiv" auf **aus** lassen (nur mithören) und die INH-LIN-Brücke weglassen. Der Sensor „Anderer Master am Bus" zeigt das an.

## Installation

1. `alde_lin.h` und `alde-3030.yaml` in den ESPHome-Ordner (z. B. `/config/esphome/`) kopieren.
2. `secrets.example.yaml` als Vorlage für die eigenen Einträge in `secrets.yaml` nutzen.
3. Bei einer **Compact 3020** bzw. **3030 Plus** die Anmeldekennung in `alde_lin.h` anpassen (`ANMELDUNG`, vorletztes Byte: `01` = 3020, `02` = 3030, `03` = 3030 Plus) – nur 3030 ist getestet.
4. Kompilieren und flashen (erstmals per USB, danach per WLAN).
5. Schalter **„Abfrage aktiv"** ist ab Werk **an**. Zum ersten Test kann er aus bleiben (nur mithören).

## Wichtig: Steuerbefehle setzen die Pumpe auf „Auto“

Getestet am 18.12.2026: **Jeder Steuerblock (0x1A) vom ESP** – egal ob Soll, Gas, Elektro, Warmwasser oder Ein/Aus – stellt am Bedienteil den Pumpenmodus von „Dauer“ auf **„Auto“** zurück. Das passiert unabhängig davon, was in Byte 5 Bit 7 oder in Byte 6/7 steht (beides getestet). Am Bedienteil selbst bleibt „Dauer“ auch über Aus/Ein erhalten.

Wer eine zweite Wärmequelle (z. B. Dieselheizung) über den Alde-Kreislauf nutzt und dafür die Pumpe auf „Dauer“ braucht, sollte die Alde während dieses Betriebs **nicht** über LIN steuern, sondern nur lesen (Pumpen-Bit Byte 5 Bit 7 überwachen).

Zum Vergleich: Auf dem **roten** Bus (Bedienteil ↔ Heizung, 9600 Baud, nur mithören!) schickt das Bedienteil bei laufender Pumpe in ID 0x03 Byte 0 = `40` (sonst `00`).

## Fehlersuche

- **„LIN-Diagnose" zeigt „nichts empfangen (auch kein Echo)":** Das Modul sendet jedes Byte als Echo zurück – kommt nicht einmal das Echo, liegt der Fehler zwischen ESP und Modul (nicht an der Alde).
  - Spannungen am Modul messen: 12V ≈ Bordspannung, SLP ≈ 3,3 V, LIN ≈ 10–12 V, INH ≈ 12 V (Baustein wach).
  - **Knopf „LIN-Pegeltest":** sendet 20 s lang Nullen. Fällt dabei die LIN-Spannung deutlich (Multimeter), treibt das Modul den Bus. Schwankt der TX-Eingang des Moduls, aber LIN bleibt bei ~12 V, kommt das Signal nicht im Transceiver an.
  - **Tipp:** Bei manchen Modulen ist die Beschriftung TX/RX aus Sicht des Moduls gemeint. Wenn die Spannungen stimmen und trotzdem kein Echo kommt, **TX und RX am Modul probehalber tauschen** (bei unserem Exemplar war das nötig).
- **Echo kommt, aber keine Antwort der Alde:** INH-LIN-Brücke prüfen (Master-Pull-up), Pin 4/Pin 2 an der gelben Buchse, Bedienteil eingeschaltet lassen.
- Ohne Master ist der Bus still – die Alde fragt nicht selbst, sie antwortet nur.

## Protokoll (kurz)

- LIN 19200 Baud, Prüfsumme bei uns „erweitert" (wird automatisch erkannt).
- Nach dem Start einmal **Anmeldung** wie das Alde Smart Control: Diagnoserahmen ID `0x3C`, Daten `10 06 B2 00 DE 41 02 00` (klassische Prüfsumme).
- Alle 500 ms **Infoblock** ID `0x1B` abfragen (8 Byte Antwort).
- **Steuerblock** ID `0x1A` (8 Byte) nur bei Änderung, abwechselnd mit der Abfrage, bis bestätigt.

### Infoblock 0x1B

| Byte | Bedeutung |
|---|---|
| 0 | Raum Zone 1 = raw × 0,5 − 42 °C |
| 1 | Raum Zone 2 (0xFE = keine Zone 2) |
| 2 | Außen = raw × 0,5 − 42 °C (0xFD = kein Fühler) |
| 3 | Bit 0–5 Soll Zone 1 = raw × 0,5 + 5 °C · Bit 6 Gas gewählt · Bit 7 „Gasventil offen" (bei uns nie gesetzt, unbestätigt) |
| 4 | Bit 0–5 Soll Zone 2 · Bit 6–7 Elektro 0–3 kW |
| 5 | Bit 0 Alde eingeschaltet · Bit 1 Brenner/Wärmeanforderung (Bedeutung noch nicht eindeutig – taktet auch bei Gas aus) · Bit 2 Störung · Bit 3–4 Warmwasser (0 aus, 1 an, 2 Boost) · Bit 5 Landstrom · Bit 7 Pumpe |
| 6–7 | bisher immer 00 |

Temperaturwerte 0xFB–0xFF = ungültig.

### Steuerblock 0x1A

`[0..2] = 00` · `[3] = Soll1 | Gas<<6` · `[4] = Soll2 | Elektro<<6` · `[5] = ein | Warmwasser<<3 | (Bit 6 wie Infoblock)` · `[6..7] = FF`. Nicht zu ändernde Werte werden aus dem letzten Infoblock übernommen, damit Einstellungen am Bedienteil erhalten bleiben.

## Quellen und Dank

Das Protokollwissen stammt aus diesen Projekten (Code wurde nicht übernommen, die Umsetzung hier ist eigenständig):

- [daviddootson/alde_3030_plus](https://github.com/daviddootson/alde_3030_plus) (MIT)
- [holdestmade/esphome-alde-3020](https://github.com/holdestmade/esphome-alde-3020) (MIT)
- [cyclemat/simple-open-camper](https://github.com/cyclemat/simple-open-camper) (PolyForm Noncommercial) – Zusammenstellung des Protokolls

## Lizenz

MIT – siehe [LICENSE](LICENSE).
