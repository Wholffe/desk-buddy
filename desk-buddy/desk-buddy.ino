/*
  Desk Buddy for the "Cheap Yellow Display" ESP32-2432S028R

  Standby: eyes, depending on the weather.   Tap: clock and weather.   (or the other way round, see settings)
  Message (ntfy): envelope, tap to read.
  Tap 5x quickly: ouch.   Stroke 3x: healthy again.
  Gear on the clock: settings on the phone (WiFi, standby, dark mode, brightness, night mode,
  message topic, update).

  Libraries (Library Manager): LovyanGFX, WiFiManager (by tzapu), ArduinoJson (7 or newer)
  Board: "ESP32 Dev Module", Partition Scheme: "Minimal SPIFFS (1.9MB APP with OTA/128KB SPIFFS)"
*/
#define LGFX_ESP32_2432S028
#include <LovyanGFX.hpp>
#include <LGFX_AUTODETECT.hpp>
#include <WiFi.h>
#include <esp_wifi.h>
#include <WiFiManager.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <esp_ota_ops.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include "display.h"
#include "quick_wifi.h"

// ---------- Things you may change ----------
#define VERSION "1.0.0"                                 // bump before every new release
const char* GITHUB_REPO = "Wholffe/desk-buddy";         // the device fetches updates from here (must be public)
const char* SETUP_HOTSPOT = "Desk-Buddy";               // name of the setup hotspot
const uint32_t INFO_MS = 7000;                          // afterwards it returns to standby
const uint32_t MESSAGES_EVERY_MS = 15000, WEATHER_EVERY_MS = 15 * 60000UL;
// -------------------------------------------

// Settings: defaults. Changed on the phone, stored on the device.
struct Settings {
  int brightnessDay = 70, brightnessNight = 8;   // percent
  bool clockStandby = false, darkMode = true;    // standby: face or clock; clock in dark mode
  bool nightMode = true, flipped = false;
  bool messagesEnabled = false;                  // receive ntfy messages
  int sleepFrom = 23 * 60, sleepUntil = 7 * 60;  // minutes since midnight
} settings;

LGFX tft;
LGFX_Sprite stripSprite(&tft);
Renderer renderer;
State state;

// Written by the network task, read by loop(), protected by "netMutex"
struct NetData { Weather weather = W_UNKNOWN; bool moon = false; int degrees = 0; std::string text, city; long offset = 0; bool hasOffset = false; std::vector<std::string> inbox; } net;
SemaphoreHandle_t netMutex;
volatile bool netPaused = false;
Preferences prefs;   // NVS keys stay as they are, so existing devices keep their settings
String ntfyTopic;    // secret ntfy topic: created on the device at first boot, never in the code
struct Lock { Lock() { xSemaphoreTake(netMutex, portMAX_DELAY); } ~Lock() { xSemaphoreGive(netMutex); } };

// ---------- Network (runs on the other core so the eyes don't stutter) ----------
bool httpGet(const String& url, String& response) {
  HTTPClient http;
  WiFiClient plain; WiFiClientSecure secure;
  secure.useBuiltinCACertBundle();   // verifies the server is genuine
  http.setConnectTimeout(8000); http.setTimeout(8000);
  bool ok = url.startsWith("https") ? http.begin(secure, url) : http.begin(plain, url);
  if (!ok) return false;
  int code = http.GET();
  if (code == 200) response = http.getString();
  else Serial.printf("HTTP %d: %.40s\n", code, url.c_str());
  http.end();
  return code == 200;
}

float latitude, longitude;
bool fetchLocation() {
  String a; JsonDocument d;
  if (!httpGet("http://ip-api.com/json/?lang=de&fields=status,city,lat,lon,offset", a) || deserializeJson(d, a) || d["status"] != "success") return false;
  latitude = d["lat"]; longitude = d["lon"];
  Lock l;
  net.city = d["city"] | ""; net.offset = d["offset"] | 0; net.hasOffset = true;
  return true;
}

bool fetchWeather() {
  String a; JsonDocument d;
  String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(latitude, 3) + "&longitude=" + String(longitude, 3) +
               "&current=temperature_2m,weather_code,is_day&timezone=auto";
  if (!httpGet(url, a) || deserializeJson(d, a) || d["current"]["weather_code"].isNull()) return false;
  int c = d["current"]["weather_code"], deg = lroundf(d["current"]["temperature_2m"].as<float>());
  bool day = d["current"]["is_day"].as<int>() == 1;
  Weather w; const char* t;
  // WMO weather codes, see open-meteo.com/en/docs
  if (c == 0)                              { w = W_SUN;    t = day ? "Sonnig" : "Klar"; }
  else if (c == 1)                         { w = W_SUN;    t = day ? "Überwiegend sonnig" : "Überwiegend klar"; }
  else if (c == 2)                         { w = W_CLOUDS; t = "Leicht bewölkt"; }
  else if (c == 3)                         { w = W_CLOUDS; t = "Bedeckt"; }
  else if (c <= 48)                        { w = W_CLOUDS; t = "Nebel"; }
  else if (c >= 51 && c <= 55)             { w = W_RAIN;   t = "Nieselregen"; }
  else if (c == 56 || c == 57 || c == 66 || c == 67)   { w = W_RAIN; t = "Eisregen"; }
  else if (c >= 71 && c <= 77)             { w = W_FROST;  t = "Schnee"; }
  else if (c == 85 || c == 86)             { w = W_FROST;  t = "Schneeschauer"; }
  else if (c >= 80 && c <= 82)             { w = W_RAIN;   t = "Regenschauer"; }
  else if (c >= 95)                        { w = W_RAIN;   t = "Gewitter"; }
  else                                     { w = W_RAIN;   t = "Regen"; }
  Lock l;
  net.weather = w; net.moon = !day; net.degrees = deg; net.text = t;
  net.offset = d["utc_offset_seconds"] | net.offset; net.hasOffset = true;
  return true;
}

// The font knows characters up to U+00FF. Emojis are dropped, typographic characters are replaced.
std::string sanitize(const char* s) {
  std::string r; int count = 0;
  while (*s && count < 160) {
    uint8_t b = *s; uint32_t c; int n;
    if (b < 0x80) { c = b; n = 1; } else if (b < 0xE0) { c = b & 31; n = 2; } else if (b < 0xF0) { c = b & 15; n = 3; } else { c = b & 7; n = 4; }
    for (int i = 1; i < n; i++) { if ((s[i] & 0xC0) != 0x80) return r; c = c << 6 | (s[i] & 63); }
    s += n;
    if (c == '\n' || c == '\r' || c == '\t') r += ' ';
    else if (c >= 0x2018 && c <= 0x201B) r += '\'';
    else if (c >= 0x201C && c <= 0x201F) r += '"';
    else if (c == 0x2013 || c == 0x2014) r += '-';
    else if (c == 0x2026) r += "...";
    else if (c == 0x20AC) r += "Euro";
    else if (c >= 0x20 && c < 0x7F) r += (char)c;
    else if (c >= 0xA0 && c <= 0xFF) { r += (char)(0xC0 | c >> 6); r += (char)(0x80 | (c & 63)); }
    else continue;
    count++;
  }
  return r.find_first_not_of(' ') == std::string::npos ? "(Inhalt nicht darstellbar)" : r;
}

bool fetchMessages() {
  static String lastId = prefs.getString("letzte", "all");
  String a;
  if (!httpGet(String("https://ntfy.sh/") + ntfyTopic + "/json?poll=1&since=" + lastId, a)) return false;
  String newest = lastId;
  for (int i = 0; i < (int)a.length();) {   // one JSON line per message
    int j = a.indexOf('\n', i); if (j < 0) j = a.length();
    JsonDocument d;
    if (!deserializeJson(d, a.substring(i, j)) && d["event"] == "message") {
      newest = d["id"].as<String>();
      std::string m = sanitize(d["message"] | "");
      Lock l; if (net.inbox.size() < 9) net.inbox.push_back(m);
    }
    i = j + 1;
  }
  if (newest != lastId) { lastId = newest; prefs.putString("letzte", lastId); }
  return true;
}

void netTask(void*) {
  bool haveLocation = false; uint32_t nextLocation = 0, nextWeather = 0, nextMessages = 0;   // next attempt
  auto due = [](uint32_t at) { return (int32_t)(millis() - at) >= 0; };
  for (;;) {
    if (!netPaused && WiFi.status() == WL_CONNECTED) {
      if (!haveLocation && due(nextLocation)) { haveLocation = fetchLocation(); nextLocation = millis() + 30000; }
      if (haveLocation && due(nextWeather)) nextWeather = millis() + (fetchWeather() ? WEATHER_EVERY_MS : 60000);
      if (settings.messagesEnabled && due(nextMessages)) nextMessages = millis() + (fetchMessages() ? MESSAGES_EVERY_MS : 60000);
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

// ---------- Setup ----------
void showNotice(const char* title, const char* l1, const char* l2 = "", const char* l3 = "") {
  tft.fillScreen(lgfx::rgb888_t(C_BG)); tft.setTextDatum(textdatum_t::baseline_center);
  tft.setTextColor(lgfx::rgb888_t(C_GOLD)); tft.setFont(&FontMedium); tft.drawString(title, 160, 60);
  tft.setTextColor(lgfx::rgb888_t(C_LIGHT)); tft.setFont(&FontSmall);
  tft.drawString(l1, 160, 110); tft.drawString(l2, 160, 140); tft.drawString(l3, 160, 170);
}

void loadSettings() {
  settings.brightnessDay = prefs.getInt("tag", settings.brightnessDay); settings.brightnessNight = prefs.getInt("nacht", settings.brightnessNight);
  settings.nightMode = prefs.getBool("ruhe", settings.nightMode); settings.flipped = prefs.getBool("dreh", settings.flipped);
  settings.clockStandby = prefs.getBool("uhr", settings.clockStandby); settings.darkMode = prefs.getBool("dunkel", settings.darkMode);
  ntfyTopic = prefs.getString("kanal", "");
  if (ntfyTopic.isEmpty()) {
    ntfyTopic = "deskbuddy-";   // only for new devices, existing ones keep their stored topic
    for (int i = 0; i < 20; i++) ntfyTopic += "abcdefghjkmnpqrstuvwxyz23456789"[esp_random() % 31];
    prefs.putString("kanal", ntfyTopic);
  }
  settings.sleepFrom = prefs.getInt("von", settings.sleepFrom); settings.sleepUntil = prefs.getInt("bis", settings.sleepUntil);
  settings.messagesEnabled = prefs.getBool("ntfy", settings.messagesEnabled);
}
int brightness(int percent) { return constrain(percent * 255 / 100, 4, 255); }

// Deletes WiFi credentials, all settings and the ntfy topic (a new one is created at next boot). Firmware stays.
void factoryReset() {
  showNotice("Zurücksetzen", "Alle Daten werden gelöscht ...");
  prefs.clear();
  WiFi.mode(WIFI_STA); WiFi.disconnect(false, true);   // true: erase stored WiFi credentials
  esp_wifi_restore();
  delay(2500);
  ESP.restart();
}

// Translates the English texts of the WiFi pages and shows the value next to sliders
const char PAGE_HEAD[] PROGMEM = R"HTML(<style>
body{background:#f4f1ea;color:#22262a}button{background:#8a6206}input:not([type=checkbox]){box-sizing:border-box;width:100%}
input[type=range]{padding:0;height:34px;accent-color:#8a6206}input[type=checkbox]{width:24px;height:24px;vertical-align:middle;margin:14px 8px 14px 0}
label{font-weight:600;display:block;margin-top:18px}input[type=checkbox]+label{display:inline}label output{float:right}
</style><script>addEventListener('DOMContentLoaded',function(){
var T={'Save':'Speichern','Back':'Zurück','Refresh':'Aktualisieren','Password':'Passwort','Show Password':'Passwort anzeigen','SSID':'WLAN-Name','Saved':'Gespeichert.','Saving Credentials':'WLAN-Daten gespeichert.','Trying to connect ESP to network.':'Verbindung wird hergestellt.','If it fails reconnect to AP to try again':'Bei einem Fehler wird der Hotspot Desk-Buddy erneut geöffnet.','Connected':'Verbunden','Not connected':'Nicht verbunden','No networks found. Refresh to scan again.':'Keine Netzwerke gefunden.'};
var w=document.createTreeWalker(document.body,4),n;while(n=w.nextNode()){var k=n.data.trim();if(k=='Saved')setTimeout(function(){location.href='/'},1200);if(T[k])n.data=n.data.replace(k,T[k])}
document.querySelectorAll('input[type=range]').forEach(function(i){var o=document.createElement('output'),f=function(){o.textContent=i.value+' %'};document.querySelector('label[for='+i.id+']').appendChild(o);i.oninput=f;f()})
})</script>)HTML";
#define MENU_ITEMS "<form action='/wifi' method='get'><button>WLAN konfigurieren</button></form><br/>" \
                   "<form action='/param' method='get'><button>Einstellungen</button></form><br/>" \
                   "<form action='/check-update' method='post'><button>Nach Updates suchen</button></form><br/>" \
                   "<form action='/factory-reset' method='post' onsubmit=\"return confirm('Alle Einstellungen, WLAN-Daten und das ntfy-Thema werden gelöscht. Fortfahren?')\">" \
                   "<button style='background:#a33b2e'>Auf Werkseinstellungen zurücksetzen</button></form><p>Version " VERSION "</p>"
const char PAGE_MENU[] PROGMEM = MENU_ITEMS;
// Shown once settings were saved: notice and the restart button on top
const char PAGE_MENU_PENDING[] PROGMEM =
    "<div style='background:#fff3cd;border:1px solid #d3a21c;border-radius:6px;padding:12px;margin-bottom:14px'>"
    "<b>Änderungen gespeichert.</b><br/>Sie werden erst nach dem Neustart wirksam.</div>"
    "<form action='/restart' method='post'><button style='background:#2f7d32'>Übernehmen und neu starten</button></form><hr/><br/>" MENU_ITEMS;
const char NOTE_SETTINGS[] PROGMEM =
    "<p style='background:#fff3cd;border:1px solid #d3a21c;border-radius:6px;padding:10px'>"
    "Änderungen werden nach dem Speichern erst mit <b>Übernehmen und neu starten</b> im Menü wirksam.</p>";
const char PAGE_RESET[] PROGMEM = "<!DOCTYPE html><html lang='de'><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                                  "<body style='font:18px/1.5 verdana,sans-serif;background:#f4f1ea;color:#22262a;padding:24px'><h1>Zurücksetzen</h1><p>Das Gerät wird auf Werkseinstellungen zurückgesetzt und neu gestartet.</p></body></html>";
const char PAGE_RESTART[] PROGMEM = "<!DOCTYPE html><html lang='de'><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                                    "<body style='font:18px/1.5 verdana,sans-serif;background:#f4f1ea;color:#22262a;padding:24px'><h1>Neustart</h1><p>Die Einstellungen werden übernommen und das Gerät neu gestartet.</p></body></html>";
const char PAGE_UPDATE_CHECK[] PROGMEM = "<!DOCTYPE html><html lang='de'><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                                         "<body style='font:18px/1.5 verdana,sans-serif;background:#f4f1ea;color:#22262a;padding:24px'><h1>Update</h1><p>Die Suche nach Updates wurde gestartet. Der Fortschritt wird auf dem Gerät angezeigt.</p></body></html>";

bool isValidTopic(const char* k) {
  size_t n = strlen(k);
  for (size_t i = 0; i < n; i++) if (!isalnum((unsigned char)k[i]) && k[i] != '-' && k[i] != '_') return false;
  return n >= 8 && n <= 64;
}

String toTimeString(int m) { char b[8]; snprintf(b, sizeof b, "%02d:%02d", m / 60 % 24, m % 60); return b; }
int toMinutes(const char* t, int fallback) { int h, m; return sscanf(t, "%d:%d", &h, &m) == 2 && h >= 0 && h < 24 && m >= 0 && m < 60 ? h * 60 + m : fallback; }

// The page that opens on the phone in the setup hotspot
struct PhonePortal {
  WiFiManager wm;
  uint32_t savedAt = 0, resetAt = 0, activeAt = 0;   // activeAt: last saved change, extends the timeout
  char hotspotPassword[9];   // new every time, contained in the QR code
  WiFiManagerParameter note{NOTE_SETTINGS};   // plain HTML, no input field
  WiFiManagerParameter clock{"clock", "Uhr im Ruhemodus anzeigen", "1", 1, settings.clockStandby ? "type='checkbox' checked" : "type='checkbox'", WFM_LABEL_AFTER};
  WiFiManagerParameter dark{"dark", "Dunkles Design für die Uhr", "1", 1, settings.darkMode ? "type='checkbox' checked" : "type='checkbox'", WFM_LABEL_AFTER};
  WiFiManagerParameter day{"day", "Helligkeit (Tag)", String(settings.brightnessDay).c_str(), 3, "type='range' min='10' max='100'"};
  WiFiManagerParameter quiet{"quiet", "Nachtmodus", "1", 1, settings.nightMode ? "type='checkbox' checked" : "type='checkbox'", WFM_LABEL_AFTER};
  WiFiManagerParameter from{"from", "Nachtmodus von", toTimeString(settings.sleepFrom).c_str(), 5, "type='time'"};
  WiFiManagerParameter until{"until", "Nachtmodus bis", toTimeString(settings.sleepUntil).c_str(), 5, "type='time'"};
  WiFiManagerParameter night{"night", "Helligkeit (Nacht)", String(settings.brightnessNight).c_str(), 3, "type='range' min='2' max='100'"};
  WiFiManagerParameter flip{"flip", "Anzeige um 180° drehen", "1", 1, settings.flipped ? "type='checkbox' checked" : "type='checkbox'", WFM_LABEL_AFTER};

  WiFiManagerParameter ntfy{"ntfy", "Nachrichten über ntfy empfangen", "1", 1, settings.messagesEnabled ? "type='checkbox' checked" : "type='checkbox'", WFM_LABEL_AFTER};
  WiFiManagerParameter topic{"topic", "ntfy-Thema (vertraulich)", ntfyTopic.c_str(), 64, "type='text' autocapitalize='none' autocorrect='off' spellcheck='false' pattern='[A-Za-z0-9_\\-]{8,64}'"};

  PhonePortal() {
    snprintf(hotspotPassword, sizeof hotspotPassword, "%08lu", (unsigned long)(esp_random() % 100000000));
    for (auto* p : {&note, &clock, &dark, &day, &quiet, &from, &until, &night, &flip, &ntfy, &topic}) wm.addParameter(p);
    wm.setTitle("Desk Buddy");
    wm.setCustomHeadElement(PAGE_HEAD);
    wm.setCustomMenuHTML(PAGE_MENU);
    wm.setParamsPage(true);
    std::vector<const char*> menu = {"custom"};
    wm.setMenu(menu);
    wm.setWebServerCallback([this]() {
      // The library accepts any firmware at /update and /u. First registration wins: blocked here.
      wm.server->on("/update", HTTP_ANY, [this]() { wm.server->send(403, "text/plain", "Zugriff verweigert"); });
      wm.server->on("/u", HTTP_ANY, [this]() { wm.server->send(403, "text/plain", "Zugriff verweigert"); });
      wm.server->on("/check-update", HTTP_POST, [this]() {
        wm.server->send(200, "text/html", PAGE_UPDATE_CHECK);
        prefs.putBool("update", true);   // the check runs after the restart, when all memory is free
        savedAt = millis() | 1;
      });
      wm.server->on("/restart", HTTP_POST, [this]() {
        wm.server->send(200, "text/html", PAGE_RESTART);
        savedAt = millis() | 1;   // restart after the response page has reached the phone
      });
      wm.server->on("/factory-reset", HTTP_POST, [this]() {
        wm.server->send(200, "text/html", PAGE_RESET);
        resetAt = millis() | 1;   // reset after the response page has reached the phone
      });
    });
    wm.setSaveParamsCallback([this]() { apply(); });
  }
  void apply() {
    int d = atoi(day.getValue()), n = atoi(night.getValue());
    if (d) settings.brightnessDay = constrain(d, 10, 100);
    if (n) settings.brightnessNight = constrain(n, 2, 100);
    settings.clockStandby = *clock.getValue(); settings.darkMode = *dark.getValue();
    prefs.putBool("uhr", settings.clockStandby); prefs.putBool("dunkel", settings.darkMode);
    settings.nightMode = *quiet.getValue(); settings.flipped = *flip.getValue();   // unchecked: the field arrives empty
    settings.sleepFrom = toMinutes(from.getValue(), settings.sleepFrom); settings.sleepUntil = toMinutes(until.getValue(), settings.sleepUntil);
    prefs.putInt("tag", settings.brightnessDay); prefs.putInt("nacht", settings.brightnessNight);
    prefs.putBool("ruhe", settings.nightMode); prefs.putBool("dreh", settings.flipped);
    prefs.putInt("von", settings.sleepFrom); prefs.putInt("bis", settings.sleepUntil);
    settings.messagesEnabled = *ntfy.getValue(); prefs.putBool("ntfy", settings.messagesEnabled);
    if (isValidTopic(topic.getValue()) && ntfyTopic != topic.getValue()) { prefs.putString("kanal", topic.getValue()); prefs.putString("letzte", "all"); }
    activeAt = millis();   // stored now, takes effect with "Übernehmen und neu starten"
    wm.setCustomMenuHTML(PAGE_MENU_PENDING);
  }
  // Runs until "Übernehmen und neu starten", new WiFi, a tap on the display or 5 min without changes. Then restarts.
  void run(bool tapToCancel) {
    int32_t x, y; activeAt = millis();
    while (tft.getTouch(&x, &y)) delay(20);
    delay(150);
    wm.setConfigPortalBlocking(false);
    wm.startConfigPortal(SETUP_HOTSPOT, hotspotPassword);
    quickwifi::drawPhoneHint(tft, SETUP_HOTSPOT, hotspotPassword, tapToCancel);
    while (millis() - activeAt < 300000UL) {
      if (resetAt && millis() - resetAt > 2000) { wm.stopConfigPortal(); factoryReset(); }
      if (wm.process()) { prefs.remove("offline"); break; }       // connected to new WiFi: leave offline mode
      if (savedAt && millis() - savedAt > 3000) break;            // response page has reached the phone
      if (tapToCancel && tft.getTouch(&x, &y)) break;
      delay(5);
    }
    showNotice("Neustart", "Gerät wird neu gestartet ...");
    delay(1000);
    ESP.restart();
  }
};

void openSettings(bool tapToCancel) { esp_ota_mark_app_valid_cancel_rollback(); netPaused = true; (new PhonePortal)->run(tapToCancel); }

// Finger on the screen at power-on: release = settings, hold 10 s = factory reset (works without a phone)
void bootTouchCheck() {
  int32_t x, y;
  if (!tft.getTouch(&x, &y)) return;
  showNotice("Startoptionen", "Loslassen: Einstellungen", "10 s halten: Zurücksetzen");
  tft.drawRect(30, 190, 260, 16, lgfx::rgb888_t(C_GRAY));
  const uint32_t HOLD_MS = 10000;
  uint32_t t0 = millis(), lastSeen = t0;
  while (millis() - lastSeen < 300) {   // short dropouts of the resistive touch don't count as release
    if (tft.getTouch(&x, &y)) lastSeen = millis();
    uint32_t held = lastSeen - t0;
    if (held >= HOLD_MS) factoryReset();
    tft.fillRect(32, 192, (int)(256 * held / HOLD_MS), 12, lgfx::rgb888_t(C_GOLD));
    delay(20);
  }
  openSettings(false);
}

// Waits for a new press. false: nothing happened for three minutes
bool waitForTap(int32_t& x, int32_t& y) {
  uint32_t t0 = millis(), released = t0;
  while (millis() - released < 60) { if (tft.getTouch(&x, &y)) released = millis(); delay(8); }   // wait for release first
  while (!tft.getTouch(&x, &y)) { if (millis() - t0 > 180000UL) return false; delay(8); }
  delay(12); tft.getTouch(&x, &y);
  return true;
}

bool connectTo(const String& ssid, const char* password) {
  showNotice("Verbinden", sanitize(ssid.c_str()).c_str());
  WiFi.disconnect(); delay(100);
  WiFi.begin(ssid.c_str(), *password ? password : nullptr);
  for (uint32_t t0 = millis(); millis() - t0 < 15000; delay(50)) if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.disconnect();
  return false;
}

bool hasStoredWifi() { wifi_config_t c = {}; esp_wifi_get_config(WIFI_IF_STA, &c); return c.sta.ssid[0]; }

// Suggests the strongest WiFi and only asks for the password
void quickSetup() {
  struct Network { String ssid; bool open; };
  std::vector<Network> networks; size_t idx = 0; int32_t x, y;
  auto scan = [&]() {
    showNotice("WLAN-Einrichtung", "Netzwerke werden gesucht ...");
    WiFi.disconnect(); networks.clear(); idx = 0;
    int n = WiFi.scanNetworks();   // strongest first
    for (int i = 0; i < n && networks.size() < 12; i++) {
      String s = WiFi.SSID(i); bool skip = s.isEmpty();
      for (auto& e : networks) skip |= e.ssid == s;
      if (!skip) networks.push_back({s, WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
    }
    WiFi.scanDelete();
  };
  scan();
  for (;;) {
    quickwifi::drawSuggestion(tft, networks.empty() ? "" : sanitize(networks[idx].ssid.c_str()));
    if (!waitForTap(x, y)) ESP.restart();   // maybe the old router is back by now
    auto choice = quickwifi::suggestionChoice(x, y, !networks.empty());
    if (choice == quickwifi::SKIP) { prefs.putBool("offline", true); return; }   // stays offline until WiFi is set up via the gear
    if (choice == quickwifi::PHONE) openSettings(false);
    if (choice == quickwifi::OTHER) { if (++idx >= networks.size()) scan(); }
    if (choice != quickwifi::YES) continue;
    quickwifi::Keyboard kb; kb.ssid = sanitize(networks[idx].ssid.c_str());
    if (networks[idx].open) { if (connectTo(networks[idx].ssid, "")) return; continue; }
    kb.draw(tft);
    for (;;) {
      if (!waitForTap(x, y)) ESP.restart();
      auto r = kb.tap(tft, x, y);
      if (r == quickwifi::Keyboard::BACK) break;
      if (r != quickwifi::Keyboard::DONE) continue;
      if (kb.text.size() < 8) { kb.error = "Mindestens 8 Zeichen"; kb.drawHeader(tft); continue; }
      if (connectTo(networks[idx].ssid, kb.text.c_str())) return;
      kb.error = "Verbindung fehlgeschlagen"; kb.draw(tft);
    }
  }
}

void connectWifi() {
  int32_t x, y;
  WiFi.mode(WIFI_STA);
  if (prefs.getBool("offline", false)) { WiFi.setAutoReconnect(false); return; }   // offline mode: no connection attempt at all
  showNotice("", "Verbindung wird hergestellt ...");
  WiFi.setAutoReconnect(true);
  if (hasStoredWifi()) {   // already set up once
    WiFi.begin();
    for (uint32_t t0 = millis(); millis() - t0 < 25000; delay(50)) {
      if (tft.getTouch(&x, &y)) openSettings(false);   // finger on the screen at power-on: settings
      if (WiFi.status() == WL_CONNECTED) return;
    }
  }
  quickSetup();
}

// ---------- Updates from GitHub ----------
// New firmware only counts as good once it runs and gets onto WiFi. Otherwise the old one boots next time.
extern "C" bool verifyRollbackLater() { return true; }

bool isNewer(const char* candidate, const char* current) {   // compares 1.10.2 with 1.9.0, a leading "v" is fine
  int a[3] = {}, b[3] = {};
  if (*candidate == 'v' || *candidate == 'V') candidate++;
  if (sscanf(candidate, "%d.%d.%d", a, a + 1, a + 2) < 1) return false;
  sscanf(current, "%d.%d.%d", b, b + 1, b + 2);
  for (int i = 0; i < 3; i++) if (a[i] != b[i]) return a[i] > b[i];
  return false;
}

void checkForUpdate() {
  if (strstr(GITHUB_REPO, "DEIN-NAME")) { showNotice("Update", "Kein Update-Server konfiguriert"); delay(5000); return; }
  showNotice("Update", "Suche nach Updates ...", "Version " VERSION);
  String a, url; JsonDocument d;
  if (!httpGet(String("https://api.github.com/repos/") + GITHUB_REPO + "/releases/latest", a) || deserializeJson(d, a)) {
    showNotice("Update", "Update-Prüfung fehlgeschlagen"); delay(5000); return;
  }
  String latest = d["tag_name"] | "";
  if (!isNewer(latest.c_str(), VERSION)) { showNotice("Update", "Software ist aktuell", "Version " VERSION); delay(4000); return; }
  for (JsonObject asset : d["assets"].as<JsonArray>())
    if (String(asset["name"] | "").endsWith(".ino.bin")) url = asset["browser_download_url"] | "";
  if (url.isEmpty()) { showNotice("Update", "Update-Datei nicht gefunden"); delay(5000); return; }
  a = String(); d.clear();

  showNotice("Update", ("Version " + latest + " wird installiert").c_str(), "Gerät nicht ausschalten");
  tft.drawRect(30, 190, 260, 16, lgfx::rgb888_t(C_GRAY));
  WiFiClientSecure secure; secure.useBuiltinCACertBundle();
  httpUpdate.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  httpUpdate.rebootOnUpdate(false);
  httpUpdate.onProgress([](int done, int total) { if (total > 0) tft.fillRect(32, 192, (int)(256LL * done / total), 12, lgfx::rgb888_t(C_GOLD)); });
  if (httpUpdate.update(secure, url) == HTTP_UPDATE_OK) { showNotice("Update installiert", "Gerät wird neu gestartet ..."); delay(1500); ESP.restart(); }
  showNotice("Update fehlgeschlagen", httpUpdate.getLastErrorString().c_str(), "Bisherige Version bleibt aktiv"); delay(6000);
}

View standbyView() { return settings.clockStandby ? INFO : EYES; }

void setup() {
  Serial.begin(115200);
  netMutex = xSemaphoreCreateMutex();
  srand(esp_random());
  prefs.begin("augen", false); loadSettings();
  tft.init(); tft.setRotation(settings.flipped ? 3 : 1); tft.setBrightness(brightness(settings.brightnessDay));
  stripSprite.setColorDepth(16);
  if (!stripSprite.createSprite(SCREEN_W, STRIP_H)) Serial.println("Not enough memory for the frame strip");
  bootTouchCheck();
  connectWifi();
  state.dark = settings.darkMode; state.view = standbyView();
  configTime(0, 0, "de.pool.ntp.org", "time.google.com");
  if (prefs.getBool("update", false)) { prefs.putBool("update", false); checkForUpdate(); }
  xTaskCreatePinnedToCore(netTask, "net", 12288, nullptr, 1, nullptr, 0);
}

// ---------- Interaction ----------
std::vector<std::string> inbox;
bool hurt = false; int strokes = 0;
uint32_t viewSince = 0, lastTap = 0, startledUntil = 0, happyUntil = 0, taps[5] = {}; bool infoPending = false;

void show(View v) { state.view = v; viewSince = millis(); }

void onTap(uint32_t t, int x, int y) {
  lastTap = t;
  if (state.view == INFO && !hurt && onGear(x, y)) openSettings(true);   // ends with a restart
  if (hurt) {
    if (t < startledUntil) return;
    if (++strokes >= 3) { hurt = false; happyUntil = t + 2600; }
    return;
  }
  for (int i = 0; i < 4; i++) taps[i] = taps[i + 1];
  taps[4] = t;
  if (taps[0] && t - taps[0] < 3000) {
    hurt = true; strokes = 0; infoPending = false; startledUntil = t + 500;
    memset(taps, 0, sizeof taps); show(EYES); return;
  }
  if (t < startledUntil || t < happyUntil) return;
  if (state.view == MESSAGE) return;   // closing a message needs a long press, see loop()
  if (!inbox.empty()) show(MESSAGE);
  else if (state.view == INFO) show(EYES);
  else { startledUntil = t + 450; infoPending = true; }
}

bool isNight = false;
void updateClock() {
  static const char* DAYS[] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
  static const char* MONTHS[] = {"Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober", "November", "Dezember"};
  long off; bool hasOffset;
  { Lock l; off = net.offset; hasOffset = net.hasOffset; state.weather = net.weather; state.moon = net.moon; state.degrees = net.degrees; state.weatherText = net.text; state.city = net.city;
    for (auto& m : net.inbox) inbox.push_back(m); net.inbox.clear(); }
  time_t now = time(nullptr);
  if (now < 1700000000 || !hasOffset) return;   // no time from the network yet
  now += off; struct tm u; gmtime_r(&now, &u);
  char b[48];
  snprintf(b, sizeof b, "%02d:%02d", u.tm_hour, u.tm_min); state.time = b;
  snprintf(b, sizeof b, "%s, %d. %s", DAYS[u.tm_wday], u.tm_mday, MONTHS[u.tm_mon]); state.date = b;
  int m = u.tm_hour * 60 + u.tm_min;
  isNight = settings.nightMode && (settings.sleepFrom > settings.sleepUntil ? (m >= settings.sleepFrom || m < settings.sleepUntil) : (m >= settings.sleepFrom && m < settings.sleepUntil));
}

void loop() {
  uint32_t t = millis();
  static uint32_t lastClock = 0, lastContact = 0; static bool wasPressed = false; static int currentBrightness = -1;
  static bool confirmed = false;
  if (!confirmed && t > 10000 && WiFi.status() == WL_CONNECTED) { confirmed = true; esp_ota_mark_app_valid_cancel_rollback(); }
  if (t - lastClock > 500 || !lastClock) { lastClock = t; updateClock(); }

  static uint32_t pressStart = 0; static bool holdArmed = false;
  int32_t x, y;   // measure twice on press, the second reading is more accurate
  if (tft.getTouch(&x, &y)) {
    if (!wasPressed) { wasPressed = true; pressStart = t; holdArmed = state.view == MESSAGE; delay(12); tft.getTouch(&x, &y); onTap(t, x, y); }
    lastContact = t;
  } else if (t - lastContact > 70) { wasPressed = false; holdArmed = false; }   // debounce

  // A message only closes after holding for 1 s, so a stray tap doesn't dismiss it.
  // Only presses that started on the message count, not the one that opened it.
  const uint32_t HOLD_MS = 1000;
  state.holdProgress = 0;
  if (holdArmed && state.view == MESSAGE) {
    uint32_t held = t - pressStart;
    if (held >= HOLD_MS) { holdArmed = false; if (!inbox.empty()) inbox.erase(inbox.begin()); show(inbox.empty() ? standbyView() : MESSAGE); }
    else state.holdProgress = held * 100 / HOLD_MS;
  }

  if (infoPending && t >= startledUntil) { infoPending = false; show(inbox.empty() ? INFO : MESSAGE); }
  if (state.view != MESSAGE && state.view != standbyView() && !hurt && t >= startledUntil && t >= happyUntil && millis() - viewSince > INFO_MS) show(standbyView());   // not t: viewSince may be newer than t

  static uint32_t lastOnline = 0;   // icon only after 5 s without WiFi, so short dropouts don't flicker
  if (WiFi.status() == WL_CONNECTED) lastOnline = t;
  state.offline = t - lastOnline > 5000;
  state.unread = hurt ? 0 : inbox.size();
  state.message = inbox.empty() ? "" : inbox[0];
  state.mood = t < startledUntil ? M_STARTLED : hurt ? M_HURT : t < happyUntil ? M_HEALED : isNight ? M_SLEEP : state.unread ? M_MAIL
             : state.weather == W_RAIN ? M_RAIN : state.weather == W_FROST || (state.weather != W_UNKNOWN && state.degrees <= 0) ? M_FROST
             : state.weather == W_SUN ? M_HAPPY : M_NEUTRAL;

  bool dimmed = isNight && state.view == standbyView() && !hurt && t - lastTap > INFO_MS;
  int b = brightness(dimmed ? settings.brightnessNight : settings.brightnessDay);
  if (b != currentBrightness) tft.setBrightness(currentBrightness = b);

  renderer.newFrame(state, t);
  for (int off = 0; off < SCREEN_H; off += STRIP_H) { renderer.strip(stripSprite, state, t, off); stripSprite.pushSprite(0, off); }
  delay(1);
}
