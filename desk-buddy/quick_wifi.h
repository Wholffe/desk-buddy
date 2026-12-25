// WiFi setup directly on the display: suggestion with three buttons and a keyboard for the password
#pragma once
#include "display.h"

namespace quickwifi {
constexpr uint32_t FIELD = 0x22262A, KEY = 0x2F353C, KEY_ALT = 0x4A5058;

inline void button(lgfx::LovyanGFX& g, int x, int y, int w, int h, const char* t, uint32_t bg, uint32_t fg, const lgfx::IFont* f = &FontSmall) {
  g.fillRoundRect(x, y, w, h, 7, bg);
  g.setFont(f); g.setTextColor(lgfx::rgb888_t(fg)); g.setTextDatum(textdatum_t::baseline_center);
  g.drawString(t, x + w / 2, y + h / 2 + (f == &FontSmall ? 6 : 8));
}

// Shorten text at the end ("..." appended) or at the front until it fits
inline std::string fitText(lgfx::LovyanGFX& g, std::string s, int width, bool showEnd = false) {
  if (g.textWidth(s.c_str()) <= width) return s;
  while (!s.empty() && g.textWidth((s + "...").c_str()) > width) {
    if (showEnd) { size_t n = 1; while (n < s.size() && (s[n] & 0xC0) == 0x80) n++; s.erase(0, n); }
    else { while (!s.empty() && (s.back() & 0xC0) == 0x80) s.pop_back(); if (!s.empty()) s.pop_back(); }
  }
  return showEnd ? "..." + s : s + "...";
}

// ---------- Page 1: "Is this your WiFi?" ----------
enum Choice { NONE, YES, OTHER, PHONE, SKIP };
inline void drawSuggestion(lgfx::LovyanGFX& g, const std::string& ssid) {
  g.fillScreen(lgfx::rgb888_t(C_BG));
  g.setTextDatum(textdatum_t::baseline_right); g.setFont(&FontSmall); g.setTextColor(lgfx::rgb888_t(C_GRAY));
  g.drawString("Überspringen", 312, 16);   // top right, touch area see suggestionChoice()
  g.setTextDatum(textdatum_t::baseline_center);
  g.setFont(&FontSmall); g.setTextColor(lgfx::rgb888_t(C_GOLD));
  g.drawString(ssid.empty() ? "WLAN-Einrichtung" : "Mit diesem WLAN verbinden?", 160, 34);
  g.setFont(&FontMedium); g.setTextColor(lgfx::rgb888_t(C_LIGHT));
  g.drawString(fitText(g, ssid.empty() ? "Kein Netzwerk gefunden" : ssid, 296).c_str(), 160, 72);
  if (!ssid.empty()) button(g, 20, 96, 280, 44, "Passwort eingeben", C_GOLD, 0x16171A);
  button(g, 20, 146, 280, 40, ssid.empty() ? "Erneut suchen" : "Anderes Netzwerk", KEY_ALT, C_LIGHT);
  button(g, 20, 192, 280, 40, "Über Smartphone einrichten", KEY, C_LIGHT);
}
inline Choice suggestionChoice(int x, int y, bool found) {
  if (y < 26 && x >= 200) return SKIP;
  if (y >= 190) return PHONE;
  if (y >= 143) return OTHER;
  return y >= 92 && found ? YES : NONE;
}

// ---------- Page 2: keyboard ----------
class Keyboard {
  int page = 0, shift = 0;   // page 0 letters, 1 digits, 2 symbols; shift: 0 off, 1 one char, 2 locked
  static constexpr int TOP = 58, ROW_H = 45;
  const char* row(int r) const {
    static const char* R[3][3] = {{"qwertzuiop", "asdfghjkl", "yxcvbnm"}, {"1234567890", "-_.,:;!?@", "#+*/=&%"}, {"()[]{}<>|\\", "\"'`^~$", ""}};
    return R[page][r];
  }
  static int indent(int r) { return r == 0 ? 0 : r == 1 ? 16 : 48; }

 public:
  std::string text, ssid, error;
  enum Result { CONTINUE, DONE, BACK };

  void drawHeader(lgfx::LovyanGFX& g) {
    g.fillRect(0, 0, 320, TOP - 2, lgfx::rgb888_t(C_BG));
    button(g, 4, 4, 38, 48, "<", KEY_ALT, C_LIGHT, &FontMedium);
    g.fillRoundRect(48, 4, 268, 48, 7, FIELD);
    g.setTextDatum(textdatum_t::baseline_left);
    g.setFont(&FontSmall); g.setTextColor(lgfx::rgb888_t(error.empty() ? C_GRAY : 0xF08A72));
    g.drawString(fitText(g, error.empty() ? "Passwort für " + ssid : error, 252).c_str(), 56, 21);
    g.setFont(&FontMedium); g.setTextColor(lgfx::rgb888_t(C_LIGHT));
    g.drawString((fitText(g, text, 244, true) + "_").c_str(), 56, 45);
  }
  void drawKeys(lgfx::LovyanGFX& g) {
    g.fillRect(0, TOP - 2, 320, 240 - TOP + 2, lgfx::rgb888_t(C_BG));
    for (int r = 0; r < 3; r++)
      for (int i = 0; row(r)[i]; i++) {
        char c[2] = {row(r)[i], 0};
        if (page == 0 && shift) c[0] -= 32;
        button(g, indent(r) + i * 32 + 1, TOP + r * ROW_H + 1, 30, ROW_H - 3, c, KEY, C_LIGHT, &FontMedium);
      }
    int y = TOP + 2 * ROW_H + 1, h = ROW_H - 3;
    if (page == 0) button(g, 1, y, 45, h, shift == 2 ? "ABC" : "Abc", shift ? C_GOLD : KEY_ALT, shift ? 0x16171A : C_LIGHT);
    else button(g, 1, y, 45, h, page == 1 ? "$ ~ <" : "123", KEY_ALT, C_LIGHT);
    button(g, 274, y, 45, h, "", KEY_ALT, C_LIGHT);          // backspace: arrow pointing left
    int m = y + h / 2;
    g.fillTriangle(284, m, 293, m - 8, 293, m + 8, C_LIGHT); g.fillRect(293, m - 2, 16, 4, C_LIGHT);
    y += ROW_H;
    button(g, 1, y, 62, h, page ? "abc" : "123", KEY_ALT, C_LIGHT);
    button(g, 65, y, 142, h, "Leerzeichen", KEY, C_GRAY);
    button(g, 209, y, 110, h, "Verbinden", C_GOLD, 0x16171A);
  }
  void draw(lgfx::LovyanGFX& g) { drawHeader(g); drawKeys(g); }

  Result tap(lgfx::LovyanGFX& g, int x, int y) {
    if (y < TOP - 2) return x < 46 ? BACK : CONTINUE;
    int r = (y - TOP) / ROW_H; if (r < 0) r = 0; if (r > 3) r = 3;
    if (r == 3) {
      if (x >= 208) return DONE;
      if (x >= 64) { typeChar(g, ' '); return CONTINUE; }
      page = page ? 0 : 1; drawKeys(g); return CONTINUE;
    }
    if (r == 2 && x < 47) { if (page == 0) shift = (shift + 1) % 3; else page = 3 - page; drawKeys(g); return CONTINUE; }
    if (r == 2 && x >= 273) { if (!text.empty()) text.pop_back(); error.clear(); drawHeader(g); return CONTINUE; }
    int i = (x - indent(r)) / 32, n = strlen(row(r));
    if (n == 0) return CONTINUE;
    if (x < indent(r)) i = 0; if (i >= n) { if (page == 2 || i > n) return CONTINUE; i = n - 1; }
    char c = row(r)[i];
    if (page == 0 && shift) c -= 32;
    typeChar(g, c);
    if (page == 0 && shift == 1) { shift = 0; drawKeys(g); }
    return CONTINUE;
  }
  void typeChar(lgfx::LovyanGFX& g, char c) { error.clear(); if (text.size() < 63) text += c; drawHeader(g); }
};

// ---------- Hint with QR code for setup on the phone ----------
inline void drawPhoneHint(lgfx::LovyanGFX& g, const char* hotspot, const char* password, bool cancelable) {
  g.fillScreen(lgfx::rgb888_t(C_BG)); g.setTextDatum(textdatum_t::baseline_center);
  g.setFont(&FontMedium); g.setTextColor(lgfx::rgb888_t(C_GOLD)); g.drawString("Einstellungen", 160, 34);
  g.fillRoundRect(14, 56, 132, 132, 6, 0xFFFFFFu);
  g.qrcode((std::string("WIFI:T:WPA;S:") + hotspot + ";P:" + password + ";;").c_str(), 20, 62, 120, 2);
  g.setTextDatum(textdatum_t::baseline_left); g.setFont(&FontSmall);
  const char* lines[] = {"QR-Code scannen", "oder WLAN:", hotspot, "Passwort:", password, "IP: 192.168.4.1"};
  const int y[] = {70, 94, 114, 138, 158, 184};
  for (int i = 0; i < 6; i++) { g.setTextColor(lgfx::rgb888_t(i == 2 || i == 4 ? C_GOLD : C_LIGHT)); g.drawString(lines[i], 158, y[i]); }
  g.setTextDatum(textdatum_t::baseline_center); g.setTextColor(lgfx::rgb888_t(C_GRAY));
  if (cancelable) g.drawString("Tippen zum Abbrechen", 160, 222);
}
}  // namespace quickwifi
