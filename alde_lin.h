// =====================================================================
// alde_lin.h  -  LIN master for the Alde Compact 3030 (ESPHome, ESP32, ESP-IDF)
// LIN-Master fuer die Alde Compact 3030 (gelbe RJ12-Buchse am Bedienteil)
//
// Version 2.3 (12/2026)
//   - read info block 0x1B every 500 ms      / Infoblock 0x1B alle 500 ms lesen
//   - control block 0x1A: on/off, setpoint zone 1, gas, electric 0-3 kW,
//     hot water off/on/boost; resent until the info block confirms (max 30 s)
//     / Steuerblock 0x1A: Ein/Aus, Soll Zone 1, Gas, Elektro, Warmwasser;
//       wiederholt, bis der Infoblock es bestaetigt (max. 30 s)
//   - listen-only mode detects another LIN master (e.g. ONDA/ICL12)
//     / Mithoer-Modus erkennt einen anderen Master
//   - diagnostics: raw bytes incl. echo, counters, level test
//
// Hardware: ESP32 + LIN transceiver module (TJA1021) on UART2, 19200 baud.
// Own implementation based on publicly documented protocol knowledge, see README.
// Use at your own risk - this controls a gas heater. / Nutzung auf eigene Gefahr.
// License: MIT
// =====================================================================
#pragma once
#include <string>
#include <cmath>
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"

namespace alde {

static const char *const TAG = "alde";
static const uart_port_t PORT = UART_NUM_2;
static const int BAUD = 19200;
static const uint8_t ID_INFO = 0x1B;
static const uint8_t ID_DIAG = 0x3C;
static const uint8_t ANMELDUNG[8] = {0x10, 0x06, 0xB2, 0x00, 0xDE, 0x41, 0x02, 0x00};  // 02 = 3030

struct Zustand {
  bool init_ok = false;
  bool verbunden = false;
  bool angemeldet = false;
  int fehlversuche = 0;
  uint8_t info[8] = {0};
  bool info_gueltig = false;
  int pruefsumme = -1;          // 0 klassisch, 1 erweitert
  uint32_t fremde_frames = 0;   // Frames anderer Master (nur im Mithoer-Modus)
  uint32_t letzter_fremder = 0;
  uint32_t antworten = 0;
  std::string roh;
  std::string diag = "noch keine Abfrage";
  uint32_t abfragen = 0, leer = 0, ohne_echo = 0;
  uint32_t pegel_bis = 0;
  int soll_wunsch = -1;         // Rohwert 0..50 (5..30 Grad), -1 = nichts
  int gas_wunsch = -1;          // 0/1, -1 = nichts
  int el_wunsch = -1;           // 0..3 kW
  int ww_wunsch = -1;           // 0 aus, 1 an, 2 Boost
  int an_wunsch = -1;           // 0 aus, 1 ein
  uint32_t gesteuert = 0;
  uint32_t steuer_start = 0;    // millis() beim Auftrag
  int versuche = 0;
  uint32_t takt = 0;
  std::string steuer_status = "noch kein Auftrag";
};
static Zustand z;

inline void init(int tx, int rx) {
  if (z.init_ok) return;
  uart_config_t c = {};
  c.baud_rate = BAUD;
  c.data_bits = UART_DATA_8_BITS;
  c.parity = UART_PARITY_DISABLE;
  c.stop_bits = UART_STOP_BITS_1;
  c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  c.source_clk = UART_SCLK_DEFAULT;
  if (uart_driver_install(PORT, 512, 0, 0, nullptr, 0) != ESP_OK) { ESP_LOGE(TAG, "UART-Treiber"); return; }
  uart_param_config(PORT, &c);
  uart_set_pin(PORT, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  gpio_pullup_en((gpio_num_t) rx);   // RX des TJA1021 ist Open-Drain
  z.init_ok = true;
  ESP_LOGI(TAG, "LIN an UART2 bereit (TX %d, RX %d, %d Baud)", tx, rx, BAUD);
}

inline uint8_t pid(uint8_t id) {
  uint8_t p0 = ((id >> 0) ^ (id >> 1) ^ (id >> 2) ^ (id >> 4)) & 1;
  uint8_t p1 = (~((id >> 1) ^ (id >> 3) ^ (id >> 4) ^ (id >> 5))) & 1;
  return (id & 0x3F) | (p0 << 6) | (p1 << 7);
}

inline uint8_t pruef(const uint8_t *d, int n, uint8_t start) {
  uint16_t s = start;
  for (int i = 0; i < n; i++) { s += d[i]; if (s > 0xFF) s -= 0xFF; }
  return (uint8_t) (~s);
}

// Break (0x00 mit einem Viertel der Baudrate) + Sync 0x55 + PID
inline void kopf(uint8_t id) {
  uart_flush_input(PORT);
  uart_set_baudrate(PORT, BAUD / 4);
  uint8_t b = 0x00;
  uart_write_bytes(PORT, (const char *) &b, 1);
  uart_wait_tx_done(PORT, pdMS_TO_TICKS(20));
  uart_set_baudrate(PORT, BAUD);
  uint8_t h[2] = {0x55, pid(id)};
  uart_write_bytes(PORT, (const char *) h, 2);
}

// Liest, was nach dem eigenen Kopf kommt (das Echo wird uebersprungen)
inline int nach_kopf(uint8_t id, uint8_t *aus, int max, int warte_ms) {
  uint8_t buf[48];
  int n = uart_read_bytes(PORT, buf, sizeof(buf), pdMS_TO_TICKS(warte_ms));
  if (n <= 0) { z.diag = "nichts empfangen (auch kein Echo)"; return 0; }
  {
    static const char *H = "0123456789ABCDEF";
    std::string d = "n=" + std::to_string(n) + ":";
    for (int i = 0; i < n && i < 20; i++) { d += ' '; d += H[buf[i] >> 4]; d += H[buf[i] & 15]; }
    z.diag = d;
  }
  uint8_t p = pid(id);
  for (int i = 0; i + 1 < n; i++) {
    if (buf[i] == 0x55 && buf[i + 1] == p) {
      int k = 0;
      for (int j = i + 2; j < n && k < max; j++) aus[k++] = buf[j];
      return k;
    }
  }
  return -1;  // eigenes Echo nicht gefunden (Verdrahtung/Modul?)
}

inline std::string hex(const uint8_t *d, int n) {
  static const char *H = "0123456789ABCDEF";
  std::string s;
  for (int i = 0; i < n; i++) { if (i) s += ' '; s += H[d[i] >> 4]; s += H[d[i] & 15]; }
  return s;
}

// Pegeltest: 20 s lang Nullbytes senden (Leitung ~40 % dominant) -> mit dem
// Multimeter an LIN/RX messbar, ob das Modul den Bus ueberhaupt treibt
inline void pegeltest_start() { z.pegel_bis = esphome::millis() + 20000UL; z.diag = "Pegeltest laeuft (20 s)"; ESP_LOGW(TAG, "Pegeltest Start"); }
inline bool pegeltest_aktiv() { return z.pegel_bis != 0 && (int32_t) (z.pegel_bis - esphome::millis()) > 0; }
inline void pegeltest_schritt() {
  if (!z.init_ok) return;
  static uint8_t null[400] = {0};
  uart_write_bytes(PORT, (const char *) null, sizeof(null));
  uint8_t buf[128];
  int n = uart_read_bytes(PORT, buf, sizeof(buf), 0);
  if (n > 0) z.diag = "Pegeltest: Echo kommt (" + std::to_string(n) + " Bytes)";
  uart_flush_input(PORT);
}

inline void anmelden() {
  if (!z.init_ok) return;
  kopf(ID_DIAG);
  uint8_t f[9];
  for (int i = 0; i < 8; i++) f[i] = ANMELDUNG[i];
  f[8] = pruef(ANMELDUNG, 8, 0);  // Diagnose: immer klassische Pruefsumme
  uart_write_bytes(PORT, (const char *) f, 9);
  uart_wait_tx_done(PORT, pdMS_TO_TICKS(20));
  vTaskDelay(pdMS_TO_TICKS(5));
  uart_flush_input(PORT);
  z.angemeldet = true;
  ESP_LOGI(TAG, "Anmeldung gesendet");
}

inline void abfrage() {
  if (!z.init_ok) return;
  kopf(ID_INFO);
  uint8_t r[16];
  int n = nach_kopf(ID_INFO, r, sizeof(r), 25);
  z.abfragen++;
  if (n == 0) z.leer++;
  if (n == -1) z.ohne_echo++;
  bool ok = false;
  if (n >= 9) {
    uint8_t p = pid(ID_INFO);
    if (r[8] == pruef(r, 8, 0)) { z.pruefsumme = 0; ok = true; }
    else if (r[8] == pruef(r, 8, p)) { z.pruefsumme = 1; ok = true; }
  }
  if (ok) {
    for (int i = 0; i < 8; i++) z.info[i] = r[i];
    z.info_gueltig = true;
    z.verbunden = true;
    z.fehlversuche = 0;
    z.antworten++;
    z.roh = hex(r, 9);
  } else {
    if (n == -1) ESP_LOGW(TAG, "eigenes Echo fehlt - Modul/Verdrahtung pruefen");
    else if (n > 0) { z.roh = "ungueltig: " + hex(r, n); }
    if (++z.fehlversuche >= 6) {
      if (z.verbunden) ESP_LOGW(TAG, "6 Abfragen ohne Antwort - getrennt");
      z.verbunden = false;
      z.angemeldet = false;   // naechster Zyklus meldet neu an
      z.fehlversuche = 0;
    }
  }
}

// Nur lesen: erkennt Kopf-Rahmen (0x55 + gueltige PID) eines anderen Masters
inline void mithoeren() {
  if (!z.init_ok) return;
  uint8_t buf[128];
  int n = uart_read_bytes(PORT, buf, sizeof(buf), 0);
  for (int i = 0; i + 1 < n; i++) {
    if (buf[i] == 0x55 && pid(buf[i + 1] & 0x3F) == buf[i + 1]) {
      z.fremde_frames++;
      z.letzter_fremder = esphome::millis();
    }
  }
}

inline bool fremder_master() { return z.letzter_fremder != 0 && esphome::millis() - z.letzter_fremder < 10000UL; }

// ---- Auswertung Infoblock 0x1B ----
inline float temp(uint8_t b) { return b >= 0xFB ? NAN : b * 0.5f - 42.0f; }
inline bool da() { return z.info_gueltig && z.verbunden; }
inline float raum1() { return da() ? temp(z.info[0]) : NAN; }
inline float raum2() { return da() && z.info[1] != 0xFE ? temp(z.info[1]) : NAN; }
inline float aussen() { return da() ? temp(z.info[2]) : NAN; }
inline float soll1() { return da() ? (z.info[3] & 0x3F) * 0.5f + 5.0f : NAN; }
inline float soll2() { return da() && z.info[1] != 0xFE ? (z.info[4] & 0x3F) * 0.5f + 5.0f : NAN; }
inline bool gas_frei() { return da() && (z.info[3] & 0x40); }
inline bool gasventil() { return da() && (z.info[3] & 0x80); }
inline float elektro_kw() { return da() ? (float) ((z.info[4] >> 6) & 3) : NAN; }
inline bool heizung_an() { return da() && (z.info[5] & 0x01); }   // = Alde eingeschaltet (Bedienteil an)
inline bool heizt() { return da() && ((z.info[5] & 0x02) || ((z.info[4] >> 6) & 3)); }  // Bit 1 oder Elektro > 0
inline bool beschaeftigt() { return da() && (z.info[5] & 0x02); }   // Byte 5 Bit 1: Brenner/Waermeanforderung (noch nicht eindeutig)
inline bool stoerung() { return da() && (z.info[5] & 0x04); }
inline int warmwasser() { return da() ? ((z.info[5] >> 3) & 3) : -1; }
inline bool landstrom() { return da() && (z.info[5] & 0x20); }
inline bool pumpe() { return da() && (z.info[5] & 0x80); }


// ---------------- Stufe 2: Steuern ----------------
static const uint8_t ID_STEUER = 0x1A;
inline void soll_setzen(float c) {
  if (isnan(c)) return;
  if (c < 5.0f) c = 5.0f;
  if (c > 30.0f) c = 30.0f;
  z.soll_wunsch = (int) lroundf((c - 5.0f) / 0.5f);
  z.steuer_start = esphome::millis();
  z.versuche = 0;
  char b[48]; snprintf(b, sizeof(b), "Soll %.1f wird gesendet", c); z.steuer_status = b;
  ESP_LOGI(TAG, "Soll Zone 1 -> %.1f (roh %d)", c, z.soll_wunsch);
}
inline void auftrag(const char *was) {
  z.steuer_start = esphome::millis(); z.versuche = 0;
  z.steuer_status = std::string(was) + " wird gesendet";
  ESP_LOGI(TAG, "Auftrag: %s", was);
}
inline void gas_setzen(bool an) { z.gas_wunsch = an ? 1 : 0; auftrag(an ? "Gas an" : "Gas aus"); }
inline void elektro_setzen(int kw) { if (kw < 0) kw = 0; if (kw > 3) kw = 3; z.el_wunsch = kw; char b[24]; snprintf(b, sizeof(b), "Elektro %d kW", kw); auftrag(b); }
inline void ww_setzen(int m) { if (m < 0) m = 0; if (m > 2) m = 2; z.ww_wunsch = m; auftrag(m == 0 ? "Warmwasser aus" : m == 1 ? "Warmwasser an" : "Warmwasser Boost"); }
inline void an_setzen(bool an) { z.an_wunsch = an ? 1 : 0; auftrag(an ? "Alde ein" : "Alde aus"); }
inline bool wunsch_offen() { return z.soll_wunsch >= 0 || z.gas_wunsch >= 0 || z.el_wunsch >= 0 || z.ww_wunsch >= 0 || z.an_wunsch >= 0; }
inline bool wunsch_erfuellt() {
  if (z.soll_wunsch >= 0 && (z.info[3] & 0x3F) != z.soll_wunsch) return false;
  if (z.gas_wunsch >= 0 && ((z.info[3] >> 6) & 1) != z.gas_wunsch) return false;
  if (z.el_wunsch >= 0 && ((z.info[4] >> 6) & 3) != z.el_wunsch) return false;
  if (z.ww_wunsch >= 0 && ((z.info[5] >> 3) & 3) != z.ww_wunsch) return false;
  if (z.an_wunsch >= 0 && (z.info[5] & 1) != z.an_wunsch) return false;
  return true;
}
inline void wunsch_loeschen() { z.soll_wunsch = z.gas_wunsch = z.el_wunsch = z.ww_wunsch = z.an_wunsch = -1; }
// Prueft den Auftrag gegen den letzten Infoblock; true = diesen Zyklus Steuerblock senden
inline bool steuern_faellig() {
  if (!wunsch_offen() || !z.info_gueltig || !z.verbunden || !z.angemeldet) return false;
  uint32_t dauer = esphome::millis() - z.steuer_start;
  std::string was = z.steuer_status.substr(0, z.steuer_status.find(" wird gesendet"));
  char b[96];
  if (z.versuche > 0 && wunsch_erfuellt()) {
    snprintf(b, sizeof(b), "%s uebernommen (%d Versuche, %.1f s)", was.c_str(), z.versuche, dauer / 1000.0f);
    z.steuer_status = b; wunsch_loeschen(); ESP_LOGI(TAG, "%s", b); return false;
  }
  if (dauer > 30000UL) {
    snprintf(b, sizeof(b), "%s NICHT uebernommen (%d Versuche, abgebrochen)", was.c_str(), z.versuche);
    z.steuer_status = b; wunsch_loeschen(); ESP_LOGW(TAG, "%s", b); return false;
  }
  return (z.takt++ % 2) == 0;   // abwechselnd senden und abfragen
}
// Steuerblock aus dem letzten Infoblock bauen, nur die gewuenschten Werte ersetzen
inline void steuern() {
  if (!z.init_ok) return;
  uint8_t d[8];
  d[0] = 0x00; d[1] = 0x00; d[2] = 0x00;
  uint8_t soll = z.soll_wunsch >= 0 ? (uint8_t) z.soll_wunsch : (z.info[3] & 0x3F);
  uint8_t gas = z.gas_wunsch >= 0 ? (uint8_t) z.gas_wunsch : ((z.info[3] >> 6) & 1);
  uint8_t el = z.el_wunsch >= 0 ? (uint8_t) z.el_wunsch : ((z.info[4] >> 6) & 3);
  uint8_t ww = z.ww_wunsch >= 0 ? (uint8_t) z.ww_wunsch : ((z.info[5] >> 3) & 3);
  d[3] = (soll & 0x3F) | (gas << 6);                         // Soll 1 + Gas
  d[4] = (z.info[4] & 0x3F) | (el << 6);                     // Soll 2 wie bisher + Elektro
  uint8_t ein = z.an_wunsch >= 0 ? (uint8_t) z.an_wunsch : (z.info[5] & 0x01);
  d[5] = ein | (ww << 3) | (z.info[5] & 0x40);               // ein/aus + Warmwasser + Bit 6
  d[6] = 0xFF; d[7] = 0xFF;
  uint8_t cs = z.pruefsumme == 1 ? pruef(d, 8, pid(ID_STEUER)) : pruef(d, 8, 0);
  kopf(ID_STEUER);
  uint8_t f[9];
  for (int i = 0; i < 8; i++) f[i] = d[i];
  f[8] = cs;
  uart_write_bytes(PORT, (const char *) f, 9);
  uart_wait_tx_done(PORT, pdMS_TO_TICKS(20));
  vTaskDelay(pdMS_TO_TICKS(5));
  uart_flush_input(PORT);
  z.gesteuert++;
  z.versuche++;
  ESP_LOGI(TAG, "Steuerblock gesendet: %s", hex(f, 9).c_str());
}

}  // namespace alde
