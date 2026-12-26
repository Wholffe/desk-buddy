// Everything you see on the screen. Knows nothing about WiFi, only the State below.
#pragma once
#include <LovyanGFX.hpp>
#include <math.h>
#include <string>
#include <vector>
#include "fonts.h"

enum Weather : uint8_t { W_UNKNOWN, W_SUN, W_CLOUDS, W_RAIN, W_FROST };
enum View : uint8_t { EYES, INFO, MESSAGE };
enum Mood : uint8_t { M_HAPPY, M_NEUTRAL, M_RAIN, M_FROST, M_SLEEP, M_STARTLED, M_MAIL, M_HURT, M_HEALED };

struct State {
  View view = EYES;
  Mood mood = M_NEUTRAL;
  Weather weather = W_UNKNOWN;
  bool moon = false;          // dark outside: moon instead of sun
  int degrees = 0;
  std::string weatherText, time = "--:--", date, city, message;
  bool dark = true;           // clock light on dark or dark on light
  int unread = 0;             // unread messages
  bool offline = false;       // no WiFi: show a crossed-out WiFi icon
  int holdProgress = 0;       // 0..100 while holding to close a message
};

constexpr int SCREEN_W = 320, SCREEN_H = 240, STRIP_H = 40;
constexpr uint32_t C_BG = 0x0C0F13, C_GOLD = 0xD3A21C, C_LIGHT = 0xF4F1EA, C_GRAY = 0xB6C0CA, C_BLUE = 0x6DB3E8;

// Clock colors
struct Palette { uint32_t bg, text, accent, gray, line, cloud, snow, moon, gear, envelopeFill, envelopeStroke; };
static const Palette PALETTE_DARK = {C_BG, C_LIGHT, C_GOLD, C_GRAY, 0x2A3038, 0xCFD8E0, 0xFFFFFF, 0xE9DFB8, 0x5A636D, C_LIGHT, 0x8A6206};
static const Palette PALETTE_LIGHT = {0xF4F1EA, 0x22262A, 0x8A6206, 0x5B646E, 0xD6D0C2, 0x8FA0AF, 0x8FA0AF, 0xC79A1E, 0xA8A498, 0x8A6206, 0xF4F1EA};

// Gear icon top right on the clock. The touch area is much larger than the icon.
constexpr int GEAR_X = 302, GEAR_Y = 18;
inline bool onGear(int x, int y) { return x > 252 && y < 60; }

// Eye shape per mood (same order as enum Mood)
struct Shape { float top, bot, tilt, pup, size; };
static const Shape SHAPES[] = {
  {0, .26f, 0, 1.1f, 1},        {0, 0, 0, 1, 1},           {.26f, 0, -20, 1.1f, .96f},
  {.2f, .16f, -6, .72f, .92f},  {1, 0, 0, 1, 1},           {0, 0, 0, .5f, 1.1f},
  {0, 0, 0, 1.3f, 1.06f},       {.34f, .16f, -17, .8f, .94f}, {0, .42f, 0, 1.12f, 1}};

inline float randf() { return rand() / (float)RAND_MAX; }

class Renderer {
  Shape cur{0, 0, 0, 1, 1};
  float lookX = 0, lookY = 0, targetX = 0, targetY = 0;
  uint32_t blinkStart = 0, nextBlink = 1500, nextGlance = 0, lastFrame = 0;
  float drops[26][3];
  struct Eye { float X, Y, w, h, top; bool closed, squint; int x0, n; int16_t upper[130], lower[130]; } eye[2];

  static uint16_t rgb565(int r, int g, int b) { return lgfx::color565(r, g, b); }
  static void drawText(lgfx::LGFX_Sprite& g, const char* t, int x, int y, const lgfx::IFont* f, uint32_t c, textdatum_t d) {
    g.setFont(f); g.setTextColor(lgfx::rgb888_t(c)); g.setTextDatum(d); g.drawString(t, x, y);
  }
  static uint32_t rgb(uint32_t c) { return c; }

  void compute(const State& s, uint32_t t) {
    Mood k = s.mood;
    const Shape& f = SHAPES[k];
    float dt = lastFrame ? fminf((t - lastFrame) / 16.7f, 8) : 1;
    lastFrame = t;
    float e = 1 - powf(k == M_STARTLED ? .6f : .86f, dt), e2 = 1 - powf(.88f, dt);
    cur.top += (f.top - cur.top) * e; cur.bot += (f.bot - cur.bot) * e; cur.tilt += (f.tilt - cur.tilt) * e;
    cur.pup += (f.pup - cur.pup) * e; cur.size += (f.size - cur.size) * e;
    if (t > nextBlink) { blinkStart = t; nextBlink = t + 1800 + randf() * 3500; }
    if (t > nextGlance) { targetX = (randf() - .5f) * 30; targetY = (randf() - .5f) * 18; nextGlance = t + 1100 + randf() * 2300; }
    float gx = 0, gy = 0;
    if (k == M_HAPPY || k == M_NEUTRAL) { gx = targetX; gy = targetY; }
    else if (k == M_RAIN) { gx = targetX * .6f; gy = 10; }
    else if (k == M_FROST) gx = targetX * .4f;
    else if (k == M_HURT) { gx = targetX * .3f - 6; gy = 9; }
    lookX += (gx - lookX) * e2; lookY += (gy - lookY) * e2;
    float blink = 0;
    if (t - blinkStart < 180 && k != M_STARTLED && k != M_SLEEP) blink = 1 - fabsf((t - blinkStart) / 90.f - 1);
    float oy = k == M_SLEEP ? sinf(t / 900.f) * 3 : k == M_MAIL ? -fabsf(sinf(t / 190.f)) * 10 + 4 : 0;
    float shake = k == M_STARTLED ? sinf(t / 18.f) * 2
                : k == M_HURT && t % 1900 < 450 ? sinf(t / 20.f) * 2.5f
                : k == M_FROST && t % 2600 < 1500 ? sinf(t / 22.f) * 1.8f : 0;
    for (int i = 0; i < 2; i++) {
      Eye& E = eye[i];
      int v = i ? 1 : -1;
      E.X = 160 + v * 76 + shake + lookX * .3f; E.Y = 120 + oy + lookY * .3f;
      E.w = 56 * cur.size; E.h = 78 * cur.size;
      E.top = fminf(1, cur.top + (1 - cur.top) * blink);
      E.closed = E.top > .93f; E.squint = k == M_HURT && i == 0;
      if (E.closed || E.squint) continue;
      float lid = E.Y - E.h + E.top * 2 * E.h, R = E.w + 4;
      bool lidOpen = cur.top < .02f && blink == 0;
      E.x0 = (int)ceilf(E.X - E.w); E.n = 0;
      for (int x = E.x0; x <= E.X + E.w && E.n < 130; x++, E.n++) {
        float dx = (x - E.X) / E.w, b = E.h * sqrtf(fmaxf(0, 1 - dx * dx)), up = E.Y - b, lo = E.Y + b;
        float q = (x - E.X + R) / (2 * R), p = 1 - q;
        if (!lidOpen) up = fmaxf(up, p * p * (lid + v * cur.tilt) + 2 * p * q * (lid - 5) + q * q * (lid - v * cur.tilt));
        if (cur.bot > .01f) { float y = E.Y + E.h - cur.bot * 2 * E.h; lo = fminf(lo, (p * p + q * q) * (y + 26) + 2 * p * q * (y - 24)); }
        E.upper[E.n] = (int)ceilf(up); E.lower[E.n] = (int)floorf(lo);
      }
    }
  }

  void drawEye(lgfx::LGFX_Sprite& g, const Eye& E, int off) {
    const uint32_t gold = lgfx::color888(0xD3, 0xA2, 0x1C);
    if (E.squint) {
      g.drawWideLine(E.X - 30, E.Y - 26 - off, E.X + 26, E.Y + 4 - off, 4, gold);
      g.drawWideLine(E.X + 26, E.Y + 4 - off, E.X - 30, E.Y + 34 - off, 4, gold);
      return;
    }
    if (E.closed) {
      int cy = lroundf(E.Y - 14) - off, cx = lroundf(E.X);
      g.fillArc(cx, cy, 43, 49, 36, 144, gold);
      for (int v = -1; v < 2; v += 2) g.fillCircle(cx + v * 37, cy + 27, 3, gold);
      return;
    }
    float px = E.X + lookX * .8f, py = E.Y + lookY * .8f, pw = 31 * cur.pup, ph = 46 * cur.pup;
    auto inside = [](float x, float y, float cx, float cy, float rx, float ry) { x = (x - cx) / rx; y = (y - cy) / ry; return x * x + y * y <= 1; };
    for (int y = max(off, (int)(E.Y - E.h)); y < min(off + STRIP_H, (int)(E.Y + E.h) + 1); y++) {
      float m = (y - E.Y + E.h) / (2 * E.h); m = m < 0 ? 0 : m > 1 ? 1 : m;
      uint16_t iris = rgb565(0x8A + m * (0xE8 - 0x8A), 0x62 + m * (0xBD - 0x62), 0x06 + m * (0x2E - 0x06));
      for (int i = 0; i < E.n; i++) {
        if (y < E.upper[i] || y > E.lower[i]) continue;
        int x = E.x0 + i;
        uint16_t c = iris;
        if (inside(x, y, px - 12, py - 20, 9, 12)) c = rgb565(255, 255, 255);
        else if (inside(x, y, px + 13, py + 20, 5, 6)) c = rgb565(0xFF, 0xF3, 0xC4);
        else if (inside(x, y, px, py, pw, ph)) c = rgb565(0x1C, 0x15, 0x03);
        g.drawPixel(x, y - off, c);
      }
    }
  }

  void envelope(lgfx::LGFX_Sprite& g, int unread, int X, int Y, const Palette& p) {
    g.fillRoundRect(X - 19, Y, 38, 24, 4, p.envelopeFill);
    g.drawWideLine(X - 16, Y + 3, X, Y + 15, 1, p.envelopeStroke);
    g.drawWideLine(X, Y + 15, X + 16, Y + 3, 1, p.envelopeStroke);
    if (unread > 1) {
      g.fillCircle(X + 24, Y + 9, 10, 0xC23B2Eu);
      drawText(g, std::to_string(unread > 9 ? 9 : unread).c_str(), X + 24, Y + 15, &FontSmall, C_LIGHT, textdatum_t::baseline_center);
    }
  }

  void gear(lgfx::LGFX_Sprite& g, int off, const Palette& p) {
    for (int i = 0; i < 8; i++) {
      float a = i * M_PI / 4, c = cosf(a), s = sinf(a);
      g.drawWideLine(lroundf(GEAR_X + c * 6), lroundf(GEAR_Y + s * 6) - off, lroundf(GEAR_X + c * 8), lroundf(GEAR_Y + s * 8) - off, 1.4f, p.gear);
    }
    g.fillCircle(GEAR_X, GEAR_Y - off, 6, p.gear);
    g.fillCircle(GEAR_X, GEAR_Y - off, 2, p.bg);
  }

  // Small WiFi icon (dot + two arcs) with a red slash, centered around X/Y
  void wifiOff(lgfx::LGFX_Sprite& g, int X, int Y, int off, uint32_t c) {
    int by = Y + 7 - off;   // bottom point the arcs grow from
    g.fillCircle(X, by, 2, c);
    g.fillArc(X, by, 6, 8, 225, 315, c);
    g.fillArc(X, by, 11, 13, 225, 315, c);
    g.drawWideLine(X - 10, Y - 7 - off, X + 10, Y + 9 - off, 1.6f, 0xE05A47u);
  }

  void eyes(lgfx::LGFX_Sprite& g, const State& s, uint32_t t, int off) {
    Mood k = s.mood;
    if (k == M_RAIN || k == M_FROST)
      for (auto& d : drops) {
        float y = fmodf(d[1] + (t % 1000000) * (k == M_RAIN ? .22f : .035f) * d[2], 250) - 5;
        if (k == M_RAIN) g.fillRect(d[0], y - off, 2, 9, rgb(0x3F6F96u));
        else g.fillCircle(fmodf(d[0] + sinf(t / 900.f + d[1]) * 8 + 320, 320), y - off, 2, rgb(0x8798A8u));
      }
    drawEye(g, eye[0], off); drawEye(g, eye[1], off);
    if (k == M_RAIN) { float p = (t % 3200) / 3200.f; if (p < .7f) g.fillEllipse(112, 186 + p * 50 - off, 5, 7, rgb(C_BLUE)); }
    if (k == M_HURT) {
      float p = (t % 2400) / 2400.f, r = fminf(1, p * 5);
      g.fillEllipse(252, 150 + fminf(p * 1.6f, .25f) * 40 + fmaxf(0, p - .25f) * 120 - off, 6 * r, 8 * r, rgb(C_BLUE));
    }
    if (k == M_SLEEP)
      for (int i = 0; i < 3; i++) {
        float p = fmodf((t % 2800) / 2800.f + i / 3.f, 1), q = 1 - p;
        uint32_t c = (uint32_t)(0x0C + (0xD9 - 0x0C) * q) << 16 | (uint32_t)(0x0F + (0xB3 - 0x0F) * q) << 8 | (uint32_t)(0x13 + (0x4A - 0x13) * q);
        drawText(g, "z", 262 + p * 26, 84 - p * 56 - off, p < .33f ? (const lgfx::IFont*)&FontSmall : p < .66f ? &FontMedium : &FontLarge, c, textdatum_t::baseline_left);
      }
    if (s.unread) envelope(g, s.unread, 160, 11 - off, PALETTE_DARK);
  }

  void weatherIcon(lgfx::LGFX_Sprite& g, const State& s, int X, int Y, uint32_t t, const Palette& p) {
    const uint32_t yellow = s.dark ? 0xF0C23Au : 0xE0A810u, cloud = p.cloud;
    if (s.weather == W_SUN && !s.moon) {
      for (int i = 0; i < 8; i++) {
        float a = i * M_PI / 4 + (t % 25133) / 4000.f, c = cosf(a), n = sinf(a);
        g.drawWideLine(X + c * 20, Y + n * 20, X + c * 26, Y + n * 26, 2, yellow);
      }
      g.fillCircle(X, Y, 14, yellow);
    } else if (s.weather == W_SUN) {
      g.fillCircle(X, Y, 19, p.moon); g.fillCircle(X + 9, Y - 6, 16, p.bg);
    } else {
      int cy = s.weather == W_RAIN || s.weather == W_FROST ? Y - 7 : Y;
      g.fillCircle(X - 13, cy + 3, 10, cloud); g.fillCircle(X, cy - 4, 14, cloud); g.fillCircle(X + 14, cy + 3, 11, cloud);
      g.fillRoundRect(X - 23, cy + 2, 48, 12, 6, cloud);
      if (cy != Y) for (int i = -1; i < 2; i++) {
        int y = Y + 12 + (t / 60 + i * 4 + 8) % 9;
        if (s.weather == W_RAIN) g.fillRect(X + i * 13 - 1, y, 3, 8, rgb(C_BLUE)); else g.fillCircle(X + i * 13, y + 3, 3, p.snow);
      }
    }
  }

  void info(lgfx::LGFX_Sprite& g, const State& s, uint32_t t, int off) {
    const Palette& p = s.dark ? PALETTE_DARK : PALETTE_LIGHT;
    gear(g, off, p);
    if (s.unread) envelope(g, s.unread, 24, 3 - off, p);
    if (s.offline) wifiOff(g, 270, 18, off, p.gray);   // left of the gear
    drawText(g, s.time.c_str(), 160, 92 - off, &FontClock, p.text, textdatum_t::baseline_center);
    drawText(g, s.date.c_str(), 160, 126 - off, &FontSmall, p.accent, textdatum_t::baseline_center);
    g.fillRect(24, 146 - off, 272, 2, p.line);
    if (s.weather == W_UNKNOWN) {
      drawText(g, s.offline ? "Keine Internetverbindung" : "Wetterdaten werden geladen ...", 160, 200 - off, &FontSmall, p.gray, textdatum_t::baseline_center);
      return;
    }
    weatherIcon(g, s, 62, 192 - off, t, p);
    std::string deg = std::to_string(s.degrees) + " \u00B0C";
    drawText(g, deg.c_str(), 104, 192 - off, &FontLarge, p.text, textdatum_t::baseline_left);
    g.setFont(&FontLarge);
    int left = 104 + g.textWidth(deg.c_str()) + 14;
    std::string c = s.city;
    g.setFont(&FontSmall);
    if (g.textWidth(c.c_str()) > 304 - left) {
      while (!c.empty() && g.textWidth((c + "...").c_str()) > 304 - left) { while (!c.empty() && (c.back() & 0xC0) == 0x80) c.pop_back(); if (!c.empty()) c.pop_back(); }
      c += "...";
    }
    drawText(g, c.c_str(), 304, 192 - off, &FontSmall, p.accent, textdatum_t::baseline_right);
    drawText(g, s.weatherText.c_str(), 104, 217 - off, &FontSmall, p.gray, textdatum_t::baseline_left);
  }

  std::string wrappedFrom; std::vector<std::string> lines; const lgfx::IFont* lineFont = &FontLarge; int lineH = 36;
  // Wraps the text and picks the largest font that fits the box
  void wrap(lgfx::LGFX_Sprite& g, const std::string& s0) {
    if (s0 == wrappedFrom && !lines.empty()) return;
    wrappedFrom = s0;
    const lgfx::IFont* fs[] = {&FontLarge, &FontMedium, &FontSmall}; const int hs[] = {36, 27, 20};
    for (int f = 0; f < 3; f++) {
      g.setFont(lineFont = fs[f]); lineH = hs[f]; lines.assign(1, "");
      size_t i = 0;
      while (i < s0.size()) {
        size_t j = s0.find(' ', i); if (j == std::string::npos) j = s0.size();
        std::string w = s0.substr(i, j - i); i = j + 1;
        if (w.empty()) continue;
        std::string v = lines.back().empty() ? w : lines.back() + " " + w;
        if (g.textWidth(v.c_str()) <= 262) { lines.back() = v; continue; }
        if (!lines.back().empty()) lines.push_back("");
        for (size_t c = 0; c < w.size();) {               // hard-break words that are too long
          size_t n = 1; while (c + n < w.size() && (w[c + n] & 0xC0) == 0x80) n++;
          if (g.textWidth((lines.back() + w.substr(c, n)).c_str()) > 262) lines.push_back("");
          lines.back() += w.substr(c, n); c += n;
        }
      }
      if ((int)lines.size() * lineH <= 136) return;
    }
    if (lines.size() > 6) { lines.resize(6); lines[5] += " ..."; }
  }

  void message(lgfx::LGFX_Sprite& g, const State& s, int off) {
    drawText(g, "Neue Nachricht", 20, 34 - off, &FontSmall, C_GOLD, textdatum_t::baseline_left);
    drawText(g, s.time.c_str(), 300, 34 - off, &FontSmall, C_GRAY, textdatum_t::baseline_right);
    g.fillRoundRect(16, 50 - off, 288, 144, 14, 0xF1E3C2u);
    wrap(g, s.message);
    int n = lines.size(), y = 122 - n * lineH / 2 + lineH * 3 / 4;
    for (int i = 0; i < n; i++) drawText(g, lines[i].c_str(), 160, y + i * lineH - off, lineFont, 0x22262A, textdatum_t::baseline_center);
    if (s.holdProgress > 0) g.fillRoundRect(16, 200 - off, 288 * s.holdProgress / 100, 5, 2, C_GOLD);
    drawText(g, s.unread > 1 ? "Gedrückt halten: Weiter" : "Gedrückt halten: Schließen", 160, 222 - off, &FontSmall, C_GRAY, textdatum_t::baseline_center);
  }

 public:
  Renderer() { for (auto& d : drops) { d[0] = randf() * 320; d[1] = randf() * 240; d[2] = .6f + randf() * .8f; } }

  // Once per frame, then strip() for each of the six strips
  void newFrame(const State& s, uint32_t t) { if (s.view == EYES) compute(s, t); }
  void strip(lgfx::LGFX_Sprite& g, const State& s, uint32_t t, int off) {
    g.fillScreen(s.view == INFO && !s.dark ? PALETTE_LIGHT.bg : PALETTE_DARK.bg);
    if (s.view == INFO) info(g, s, t, off);
    else if (s.view == MESSAGE) message(g, s, off);
    else eyes(g, s, t, off);
  }
};
