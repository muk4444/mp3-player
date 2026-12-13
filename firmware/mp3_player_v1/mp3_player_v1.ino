// =====================================================================
//  MP3-Player auf Waveshare ESP32-S3-LCD-1.47B
//  - Scrollrad (HDD-Spindelmotor), BOOT-Taste, Lauter, Leiser, Play/Pause
//  - microSD mit Ordnern Alben, Kuenstler, Playlisten, Favoriten, Hoerbuecher, Podcasts
//  - MP3, M4A/AAC, FLAC, WAV, Ogg Vorbis, Opus ueber den DAC TLV320DAC3100
//  - Cover in der Liste und gross im Player
//
//  Arduino IDE: Board "ESP32S3 Dev Module" (oder Waveshare ESP32-S3-LCD-1.47), esp32-Core 3.3.x,
//  USB CDC On Boot: Enabled, PSRAM: OPI PSRAM, Partition Scheme: "Huge APP (3MB No OTA/1MB SPIFFS)".
//  Bibliotheken: siehe README im Repository.
// =====================================================================
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>
#include <SD_MMC.h>
#include <Preferences.h>
#include <vector>
#include "config.h"
#include "ui.h"
#include "wheel.h"
#include "buttons.h"
#include "library.h"
#include "player.h"
#include "netz.h"

#define FW_VERSION "1.0"

Adafruit_ST7789 tft(&SPI, LCD_CS, LCD_DC, LCD_RST);
GFXcanvas16* canvas = nullptr;
int W, H;

static Preferences uiPrefs;

#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

const int HEADER_H = 16;
const int ROW_H = 36;

// =====================================================================
// Ansichten
// =====================================================================
enum ItemKind : uint8_t { K_MENU, K_GROUP, K_ARTIST, K_ARTIST_ALL, K_TRACK, K_PLAYLIST, K_RESUME, K_SHUFFLE_ALL, K_SETTING, K_TEXT };
enum MenuId : uint8_t { M_NOW, M_ALBUMS, M_ARTISTS, M_PLAYLISTS, M_FAVORITES, M_BOOKS, M_PODCASTS, M_ALL, M_RANDOM, M_SETTINGS };
enum SettingId : uint8_t { S_SHUFFLE, S_REPEAT, S_BRIGHT, S_SLEEP, S_WIFI, S_WIFI_SETUP, S_RESCAN, S_HELP, S_INFO };
enum ViewType : uint8_t { VT_LIST, VT_PLAYER };

struct Item {
  uint8_t kind;
  int32_t ref;
  int32_t pos;   // Stelle in View::tracks (bei Titeln)
};

struct View {
  ViewType type = VT_LIST;
  String title;
  std::vector<Item> items;
  std::vector<uint32_t> tracks;   // Abspielliste dieser Ansicht
  std::vector<String> texts;      // K_TEXT: Zeile ref -> texts[2*ref], texts[2*ref+1]
  int sel = 0;
  float scroll = 0;
  uint32_t selSince = 0;
};

static std::vector<View> views;

struct RowInfo {
  String label, sub;
  uint32_t cover = 0;
  bool useCover = false;
  IconId icon = IC_NONE;
  uint16_t tile = COL_PANEL;
  bool chevron = false;
  bool playing = false;
  bool favorite = false;
};

// ----- Player-Bildschirm -----
enum Focus : uint8_t { F_SEEK, F_SHUFFLE, F_PREV, F_PLAY, F_NEXT, F_REPEAT, F_FAV, F_VOL, F_COUNT };
enum EditMode : uint8_t { E_NONE, E_SEEK, E_VOL };
static int focus = F_PLAY;
static EditMode editMode = E_NONE;
static int32_t seekTarget = 0;
static uint32_t editSince = 0;

static uint16_t* bigCover = nullptr;
static int32_t bigCoverFor = -2;
static bool bigCoverOk = false;
static uint16_t coverAvg = COL_PANEL;
static uint32_t playerSince = 0;

// ----- Allgemeiner Zustand -----
static bool locked = false;
static String toastText;
static uint32_t toastUntil = 0;
static uint32_t volUntil = 0;
static bool dirty = true;
static uint32_t lastRender = 0, lastInput = 0;
static bool screenOn = true;
static int brightIdx = 3, sleepIdx = 1;
static const uint8_t BRIGHT[4] = {40, 90, 160, 255};
static const uint32_t SLEEP_MS[4] = {30000, 60000, 300000, 0};
static const char* const SLEEP_TXT[4] = {"30 Sekunden", "1 Minute", "5 Minuten", "nie"};
static uint32_t lastTrackChange = 0;
static int bootRepeats = 0;

// Vorwaertsdeklarationen
void openMain();
void openPlayer();
void render();
void toast(const String& s);

// =====================================================================
// Hilfen
// =====================================================================
static String fmtTime(uint32_t s) {
  char b[16];
  if (s >= 3600) snprintf(b, sizeof(b), "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  else snprintf(b, sizeof(b), "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
  return String(b);
}

static String countText(size_t n, const char* one, const char* many) {
  return String((unsigned)n) + " " + (n == 1 ? one : many);
}

void toast(const String& s) {
  toastText = s;
  toastUntil = millis() + 1600;
  dirty = true;
}

static void setBacklight(uint8_t v) { ledcWrite(LCD_BL, v); }

static View& top() { return views.back(); }

static View& pushList(const String& title) {
  views.emplace_back();
  View& v = views.back();
  v.title = title;
  v.selSince = millis();
  dirty = true;
  return v;
}

static void addText(View& v, const String& a, const String& b) {
  v.items.push_back({K_TEXT, (int32_t)(v.texts.size() / 2), 0});
  v.texts.push_back(a);
  v.texts.push_back(b);
}

static void goBack() {
  if (views.size() > 1) {
    views.pop_back();
    editMode = E_NONE;
    dirty = true;
  }
}

static void goHome() {
  while (views.size() > 1) views.pop_back();
  editMode = E_NONE;
  // Hauptmenue neu aufbauen (z.B. "Laeuft gerade" erscheint/verschwindet)
  int sel = views.empty() ? 0 : views[0].sel;
  views.clear();
  openMain();
  top().sel = constrain(sel, 0, (int)top().items.size() - 1);
  top().scroll = top().sel;
  dirty = true;
}

// =====================================================================
// Listen aufbauen
// =====================================================================
static void addTrackItems(View& v, const std::vector<uint32_t>& tracks) {
  v.tracks = tracks;
  if (tracks.size() > 2) v.items.push_back({K_SHUFFLE_ALL, 0, 0});
  for (size_t i = 0; i < tracks.size(); i++) v.items.push_back({K_TRACK, (int32_t)tracks[i], (int32_t)i});
}

void openMain() {
  View& v = pushList("MP3-Player");
  if (Player::current() >= 0) v.items.push_back({K_MENU, M_NOW, 0});
  const uint8_t order[] = {M_ALBUMS, M_ARTISTS, M_PLAYLISTS, M_FAVORITES, M_BOOKS, M_PODCASTS, M_ALL, M_RANDOM, M_SETTINGS};
  for (uint8_t m : order) v.items.push_back({K_MENU, m, 0});
}

static void openGroupList(const String& title, const std::vector<uint32_t>& groups, const char* emptyHint) {
  View& v = pushList(title);
  for (uint32_t g : groups) v.items.push_back({K_GROUP, (int32_t)g, 0});
  if (groups.empty()) addText(v, "Noch leer", emptyHint);
}

static void openGroup(uint32_t gi) {
  const Group& g = lib.groups[gi];
  View& v = pushList(lib.str(g.label));
  uint32_t rt, rs;
  if ((g.section == SEC_HOERBUECHER || g.section == SEC_PODCASTS) && Player::resumeInfo(g.dir, &rt, &rs)) {
    v.items.push_back({K_RESUME, (int32_t)gi, 0});
  }
  addTrackItems(v, g.tracks);
}

static void openTrackList(const String& title, const std::vector<uint32_t>& tracks, const char* emptyHint) {
  View& v = pushList(title);
  addTrackItems(v, tracks);
  if (tracks.empty()) addText(v, "Noch leer", emptyHint);
}

static void openArtists() {
  View& v = pushList("Künstler");
  for (size_t i = 0; i < lib.artists.size(); i++) v.items.push_back({K_ARTIST, (int32_t)i, 0});
  if (lib.artists.empty()) addText(v, "Noch leer", "Ordner Künstler/Name/ befüllen");
}

static void openArtist(uint32_t ai) {
  const Artist& a = lib.artists[ai];
  View& v = pushList(lib.str(a.name));
  v.items.push_back({K_ARTIST_ALL, (int32_t)ai, 0});
  for (uint32_t g : a.groups) v.items.push_back({K_GROUP, (int32_t)g, 0});
}

static void openPlaylists() {
  View& v = pushList("Playlisten");
  for (size_t i = 0; i < lib.playlists.size(); i++) v.items.push_back({K_PLAYLIST, (int32_t)i, 0});
  if (lib.playlists.empty()) addText(v, "Noch leer", ".m3u-Dateien oder Ordner in Playlisten/");
}

static void openSettings() {
  View& v = pushList("Einstellungen");
  const uint8_t s[] = {S_SHUFFLE, S_REPEAT, S_BRIGHT, S_SLEEP, S_WIFI, S_WIFI_SETUP, S_RESCAN, S_HELP, S_INFO};
  for (uint8_t id : s) v.items.push_back({K_SETTING, id, 0});
}

static void openHelp() {
  View& v = pushList("Tastenbelegung");
  addText(v, "Rad", "Blättern, im Player Knopf wählen");
  addText(v, "BOOT kurz", "Öffnen / Knopf drücken");
  addText(v, "BOOT lang", "Zurück");
  addText(v, "BOOT 2 s halten", "Zum Hauptmenü");
  addText(v, "Play/Pause", "Abspielen / Pause");
  addText(v, "Play 2x / 3x", "Nächster / voriger Titel");
  addText(v, "Play lang", "Player öffnen / schließen");
  addText(v, "Lauter / Leiser", "Lautstärke (halten = schnell)");
  addText(v, "Play + Lauter", "Vorspulen (halten)");
  addText(v, "Play + Leiser", "Zurückspulen (halten)");
  addText(v, "BOOT + Lauter", "Favorit an/aus");
  addText(v, "BOOT + Play", "Zufall an/aus");
  addText(v, "BOOT + Leiser", "Wiederholen wechseln");
  addText(v, "Lauter + Leiser 1 s", "Tastensperre an/aus");
}

static void openInfo() {
  View& v = pushList("Info");
  addText(v, "Firmware", FW_VERSION);
  addText(v, "Titel", String((unsigned)lib.tracks.size()));
  addText(v, "Alben", String((unsigned)lib.albumGroups.size()));
  addText(v, "Künstler", String((unsigned)lib.artists.size()));
  addText(v, "Hörbücher / Podcasts", String((unsigned)lib.bookGroups.size()) + " / " + String((unsigned)lib.podcastGroups.size()));
  if (lib.mounted()) {
    char b[48];
    snprintf(b, sizeof(b), "%.1f von %.1f GB belegt", SD_MMC.usedBytes() / 1e9, SD_MMC.totalBytes() / 1e9);
    addText(v, "SD-Karte", b);
  } else addText(v, "SD-Karte", "nicht gefunden");
  addText(v, "DAC", Player::dacFound() ? "TLV320DAC3100 gefunden" : "nicht gefunden (I2C prüfen)");
  addText(v, "WLAN", Netz::address().length() ? Netz::address() : Netz::statusText());
  addText(v, "Freier Speicher", String(ESP.getFreePsram() / 1024) + " KB PSRAM");
}

static void openWifiHelp() {
  View& v = pushList("WLAN einrichten");
  addText(v, "1. Am Handy", "WLAN \"MP3-Player\" wählen");
  addText(v, "2. Anmeldeseite", "öffnet sich von selbst");
  addText(v, "3. Heimnetz wählen", "und Passwort eingeben");
  addText(v, "4. Danach im Browser", "http://mp3-player.local");
  addText(v, "Kein Fenster?", "Im Browser 192.168.4.1 öffnen");
}

void openPlayer() {
  if (!views.empty() && top().type == VT_PLAYER) return;
  views.emplace_back();
  top().type = VT_PLAYER;
  top().title = "Läuft gerade";
  focus = F_PLAY;
  editMode = E_NONE;
  playerSince = millis();
  dirty = true;
}

// =====================================================================
// Zeileninhalt
// =====================================================================
static RowInfo rowInfo(const View& v, const Item& it) {
  RowInfo r;
  switch (it.kind) {
    case K_MENU:
      r.chevron = true;
      switch (it.ref) {
        case M_NOW: {
          r.label = "Läuft gerade";
          int32_t c = Player::current();
          if (c >= 0) { r.sub = lib.str(lib.tracks[c].title); r.cover = lib.tracks[c].cover; r.useCover = r.cover != 0; }
          r.icon = IC_PLAY; r.tile = RGB(50, 190, 110);
          break;
        }
        case M_ALBUMS:    r.label = "Alben"; r.sub = countText(lib.albumGroups.size(), "Album", "Alben"); r.icon = IC_DISC; r.tile = RGB(225, 90, 70); break;
        case M_ARTISTS:   r.label = "Künstler"; r.sub = countText(lib.artists.size(), "Künstler", "Künstler"); r.icon = IC_PERSON; r.tile = RGB(80, 135, 230); break;
        case M_PLAYLISTS: r.label = "Playlisten"; r.sub = countText(lib.playlists.size(), "Playlist", "Playlisten"); r.icon = IC_LIST; r.tile = RGB(150, 95, 220); break;
        case M_FAVORITES: r.label = "Favoriten"; r.sub = countText(Player::favoriteTracks().size(), "Titel", "Titel"); r.icon = IC_HEART; r.tile = RGB(230, 65, 110); break;
        case M_BOOKS:     r.label = "Hörbücher"; r.sub = countText(lib.bookGroups.size(), "Hörbuch", "Hörbücher"); r.icon = IC_BOOK; r.tile = RGB(225, 155, 45); break;
        case M_PODCASTS:  r.label = "Podcasts"; r.sub = countText(lib.podcastGroups.size(), "Podcast", "Podcasts"); r.icon = IC_MIC; r.tile = RGB(50, 175, 165); break;
        case M_ALL:       r.label = "Alle Titel"; r.sub = countText(lib.allTitles.size(), "Titel", "Titel"); r.icon = IC_NOTE; r.tile = RGB(115, 115, 135); break;
        case M_RANDOM:    r.label = "Alles zufällig"; r.sub = "Mix aus allen Titeln"; r.icon = IC_SHUFFLE; r.tile = RGB(85, 185, 85); r.chevron = false; break;
        case M_SETTINGS:  r.label = "Einstellungen"; r.icon = IC_GEAR; r.tile = RGB(95, 95, 110); break;
      }
      break;
    case K_GROUP: {
      const Group& g = lib.groups[it.ref];
      r.label = lib.str(g.label);
      r.sub = lib.str(g.sub);
      if (r.sub.length()) r.sub += "  ";
      r.sub += countText(g.tracks.size(), "Titel", "Titel");
      r.cover = g.cover; r.useCover = true;
      r.icon = (g.section == SEC_HOERBUECHER) ? IC_BOOK : (g.section == SEC_PODCASTS) ? IC_MIC : (g.section == SEC_PLAYLISTEN) ? IC_LIST : IC_DISC;
      r.chevron = true;
      break;
    }
    case K_ARTIST: {
      const Artist& a = lib.artists[it.ref];
      r.label = lib.str(a.name);
      r.sub = countText(a.groups.size(), "Album", "Alben") + ", " + countText(a.tracks.size(), "Titel", "Titel");
      r.icon = IC_PERSON;
      r.useCover = true;
      for (uint32_t g : a.groups) if (lib.groups[g].cover) { r.cover = lib.groups[g].cover; break; }
      r.chevron = true;
      break;
    }
    case K_ARTIST_ALL:
      r.label = "Alle Titel";
      r.sub = countText(lib.artists[it.ref].tracks.size(), "Titel", "Titel");
      r.icon = IC_NOTE; r.tile = RGB(115, 115, 135);
      r.chevron = true;
      break;
    case K_TRACK: {
      const Track& t = lib.tracks[it.ref];
      r.label = lib.str(t.title);
      r.sub = lib.str(t.artist);
      if (t.album && strcmp(lib.str(t.album), v.title.c_str()) != 0) {
        if (r.sub.length()) r.sub += " - ";
        r.sub += lib.str(t.album);
      }
      r.cover = t.cover; r.useCover = true;
      r.icon = IC_NOTE;
      r.playing = Player::active() && Player::current() == it.ref;
      r.favorite = Player::isFavorite(it.ref);
      break;
    }
    case K_PLAYLIST: {
      const Playlist& p = lib.playlists[it.ref];
      r.label = lib.str(p.name);
      if (p.group >= 0) { r.sub = countText(lib.groups[p.group].tracks.size(), "Titel", "Titel"); r.cover = lib.groups[p.group].cover; r.useCover = true; }
      else r.sub = "Playlist-Datei";
      r.icon = IC_LIST; r.tile = RGB(150, 95, 220);
      r.chevron = true;
      break;
    }
    case K_RESUME: {
      const Group& g = lib.groups[it.ref];
      uint32_t t = 0, s = 0;
      Player::resumeInfo(g.dir, &t, &s);
      r.label = "Weiterhören";
      r.sub = String(lib.str(lib.tracks[t].title)) + " bei " + fmtTime(s);
      r.icon = IC_RESUME; r.tile = RGB(50, 190, 110);
      break;
    }
    case K_SHUFFLE_ALL:
      r.label = "Alle zufällig abspielen";
      r.sub = countText(v.tracks.size(), "Titel", "Titel");
      r.icon = IC_SHUFFLE; r.tile = RGB(85, 185, 85);
      break;
    case K_SETTING:
      switch (it.ref) {
        case S_SHUFFLE: r.label = "Zufallswiedergabe"; r.sub = Player::shuffle() ? "An" : "Aus"; r.icon = IC_SHUFFLE; r.tile = RGB(85, 185, 85); break;
        case S_REPEAT: {
          RepeatMode m = Player::repeat();
          r.label = "Wiederholen";
          r.sub = m == REPEAT_OFF ? "Aus" : m == REPEAT_ALL ? "Alle Titel" : "Einen Titel";
          r.icon = m == REPEAT_ONE ? IC_REPEAT1 : IC_REPEAT; r.tile = RGB(80, 135, 230);
          break;
        }
        case S_BRIGHT: r.label = "Helligkeit"; r.sub = String((brightIdx + 1) * 25) + " %"; r.icon = IC_SUN; r.tile = RGB(225, 155, 45); break;
        case S_SLEEP:  r.label = "Bildschirm aus nach"; r.sub = SLEEP_TXT[sleepIdx]; r.icon = IC_MOON; r.tile = RGB(95, 95, 160); break;
        case S_WIFI:
          r.label = "WLAN";
          r.sub = Netz::enabled() ? Netz::statusText() : String("Aus");
          if (Netz::enabled() && Netz::address().length()) r.sub = "An  " + Netz::address().substring(7) + "  (mp3-player.local)";
          r.icon = IC_WIFI; r.tile = RGB(80, 135, 230);
          break;
        case S_WIFI_SETUP:
          r.label = "WLAN einrichten";
          r.sub = Netz::inSetup() ? "Läuft: am Handy \"MP3-Player\" wählen" : Netz::configured() ? "Anderes Heimnetz wählen" : "Heimnetz über das Handy eingeben";
          r.icon = IC_WIFI; r.tile = RGB(50, 175, 165); r.chevron = true;
          break;
        case S_RESCAN: r.label = "Bibliothek neu einlesen"; r.sub = "Nach Änderungen auf der Karte"; r.icon = IC_REFRESH; r.tile = RGB(50, 175, 165); break;
        case S_HELP:   r.label = "Tastenbelegung"; r.icon = IC_KEYS; r.tile = RGB(150, 95, 220); r.chevron = true; break;
        case S_INFO:   r.label = "Info"; r.icon = IC_INFO; r.tile = RGB(95, 95, 110); r.chevron = true; break;
      }
      break;
    case K_TEXT:
      r.label = v.texts[it.ref * 2];
      r.sub = v.texts[it.ref * 2 + 1];
      break;
  }
  return r;
}

// =====================================================================
// Zeichnen
// =====================================================================
// Text in Breite w, bei Bedarf als Lauftext
static void drawText(int x, int y, int w, const String& utf8, int size, uint16_t fg, uint16_t bg, bool marquee, uint32_t since) {
  char cp[200];
  toCp437(utf8.c_str(), cp, sizeof(cp));
  int tw = textWidth(cp, size);
  int off = marquee ? marqueeOffset(tw, w, millis() - since) : 0;
  if (off > 0) { drawTextClipped(x, y, w, cp, size, fg, bg, off); return; }
  int maxChars = w / (6 * size);
  if ((int)strlen(cp) > maxChars) {
    cp[maxChars] = 0;
    if (maxChars >= 2 && !marquee) { cp[maxChars - 1] = '.'; cp[maxChars - 2] = '.'; }
  }
  canvas->setTextSize(size);
  canvas->setTextColor(fg);
  canvas->setCursor(x, y);
  canvas->print(cp);
}

static bool textTooLong(const String& utf8, int size, int w) {
  char cp[200];
  toCp437(utf8.c_str(), cp, sizeof(cp));
  return textWidth(cp, size) > w;
}

static void drawHeader(const String& title) {
  canvas->fillRect(0, 0, W, HEADER_H, COL_BG);
  drawText(8, 4, 190, title, 1, COL_TXT_SEL, COL_BG, false, 0);
  int x = W - 10;
  auto icon = [&](IconId id, uint16_t c) { x -= 11; drawIcon(id, x, 4, 9, c, COL_BG); };
  if (locked) icon(IC_LOCK, COL_RED);
  if (Player::active()) icon(Player::paused() ? IC_PAUSE : IC_PLAY, COL_TXT_SEL);
  if (Player::shuffle()) icon(IC_SHUFFLE, COL_ACCENT);
  if (Player::repeat() != REPEAT_OFF) icon(Player::repeat() == REPEAT_ONE ? IC_REPEAT1 : IC_REPEAT, COL_ACCENT);
  if (Player::headphones()) icon(IC_HEADPHONES, COL_TXT);
  // Lautstaerke als kleine Zahl
  char vb[8];
  snprintf(vb, sizeof(vb), "%d", Player::muted() ? 0 : Player::volume());
  x -= 6 * strlen(vb) + 12;
  drawIcon(IC_SPEAKER, x, 4, 8, COL_DIM, COL_BG);
  canvas->setTextSize(1);
  canvas->setTextColor(COL_DIM);
  canvas->setCursor(x + 10, 4);
  canvas->print(vb);
  canvas->drawFastHLine(0, HEADER_H - 1, W, COL_PANEL);
}

// Sichtbarer Listenbereich unter der Kopfzeile
const int LIST_TOP = HEADER_H + 2;
const int LIST_BOTTOM = 2;   // Abstand zum unteren Rand

// Erste sichtbare Zeile (als Kommazahl) fuer eine Auswahl-Position.
// Die Auswahl bleibt in der Mitte, aber am Anfang und Ende der Liste wird
// nicht weitergerollt: der erste Eintrag sitzt dann oben am Rand, der letzte
// unten am Rand, und der Auswahlbalken wandert dorthin.
static float listOffset(float selPos, int n) {
  float rows = (float)(H - LIST_BOTTOM - LIST_TOP) / ROW_H;   // passende Zeilen (z.B. 4,2)
  float maxOff = n - rows;
  if (maxOff <= 0) return 0;
  float off = selPos - (rows - 1) / 2;
  if (off < 0) off = 0;
  if (off > maxOff) off = maxOff;
  return off;
}

static bool renderList(View& v) {
  bool animating = false;
  canvas->fillScreen(COL_BG);

  int n = v.items.size();
  float off = listOffset(v.scroll, n);
  // Auswahlbalken: folgt v.scroll (weich), am Listenende bis an den Rand
  int barY = LIST_TOP + (int)lroundf((v.scroll - off) * ROW_H);
  if (n > 0) canvas->fillRoundRect(6, barY, W - 18, ROW_H, 9, COL_HL);

  for (int i = 0; i < n; i++) {
    float yf = LIST_TOP + (i - off) * ROW_H + ROW_H / 2;   // Zeilenmitte
    if (yf < HEADER_H - ROW_H || yf > H + ROW_H / 2) continue;
    int y = (int)lroundf(yf);
    bool sel = i == v.sel;
    uint16_t bg = sel ? COL_HL : COL_BG;
    RowInfo r = rowInfo(v, v.items[i]);
    int tx = 14;
    if (r.icon != IC_NONE || r.useCover) {
      int ix = 13, iy = y - THUMB / 2;
      if (r.useCover) drawCoverThumb(ix, iy, r.cover, r.icon, bg);
      else drawTile(ix, iy, THUMB, r.icon, r.tile);
      tx = 52;
    }
    int right = W - 30;
    if (r.playing) { drawIcon(IC_SPEAKER, right + 4, y - 5, 10, sel ? COL_TXT_SEL : COL_ACCENT, bg); }
    else if (r.chevron) drawText(right + 7, y - 4, 8, ">", 1, sel ? COL_TXT_SEL : COL_DIM, bg, false, 0);
    else if (r.favorite) drawIcon(IC_HEART, right + 5, y - 4, 9, sel ? COL_TXT_SEL : COL_RED, bg);
    int tw = right - tx - 2;
    uint16_t fg = sel ? COL_TXT_SEL : COL_TXT;
    if (r.sub.length()) {
      drawText(tx, y - 13, tw, r.label, 2, fg, bg, sel, v.selSince);
      drawText(tx, y + 6, tw, r.sub, 1, sel ? RGB(200, 215, 255) : COL_DIM, bg, sel, v.selSince);
      if (sel && (textTooLong(r.label, 2, tw) || textTooLong(r.sub, 1, tw))) animating = true;
    } else {
      drawText(tx, y - 8, tw, r.label, 2, fg, bg, sel, v.selSince);
      if (sel && textTooLong(r.label, 2, tw)) animating = true;
    }
  }
  // Scrollleiste
  if (n > 1) {
    int areaH = H - HEADER_H - 8;
    int barH = max(14, areaH * 4 / n);
    int barY = HEADER_H + 4 + (areaH - barH) * v.sel / (n - 1);
    canvas->fillRoundRect(W - 7, barY, 3, barH, 1, COL_DIM);
  }
  drawHeader(v.title);
  return animating;
}

// ----- Player -----
static void loadBigCoverIfNeeded() {
  int32_t cur = Player::current();
  if (cur == bigCoverFor) return;
  bigCoverFor = cur;
  bigCoverOk = false;
  coverAvg = COL_PANEL;
  if (cur < 0 || !bigCover) return;
  bigCoverOk = lib.loadBigCover(cur, bigCover, BIG_COVER);
  if (bigCoverOk) {
    uint32_t r = 0, g = 0, b = 0, n = BIG_COVER * BIG_COVER;
    for (uint32_t i = 0; i < n; i++) {
      uint16_t p = bigCover[i];
      r += p >> 11; g += (p >> 5) & 63; b += p & 31;
    }
    coverAvg = ((r / n) << 11) | ((g / n) << 5) | (b / n);
  }
}

static void drawControl(int slot, IconId id, uint16_t col, bool focused, bool editing) {
  const int x0 = 158, y0 = 132, sw = 22;
  int x = x0 + slot * sw;
  if (focused) {
    if (editing) canvas->fillRoundRect(x, y0, sw - 1, 24, 6, COL_ACCENT);
    else canvas->fillRoundRect(x, y0, sw - 1, 24, 6, COL_HL);
  }
  drawIcon(id, x + 3, y0 + 5, 14, col, focused ? COL_HL : COL_BG);
}

static bool renderPlayer() {
  loadBigCoverIfNeeded();
  int32_t cur = Player::current();
  uint32_t now = millis();

  // Hintergrund: Verlauf aus der Coverfarbe
  uint16_t topCol = darken565(coverAvg, 90);
  for (int y = 0; y < H; y++) canvas->drawFastHLine(0, y, W, blend565(topCol, COL_BG, y * 255 / H));

  // Cover
  const int cx = 10, cy = 24;
  if (bigCoverOk) {
    canvas->drawRGBBitmap(cx, cy, bigCover, BIG_COVER, BIG_COVER);
  } else {
    canvas->fillRoundRect(cx, cy, BIG_COVER, BIG_COVER, 10, COL_PANEL);
    drawIcon(IC_NOTE, cx + 38, cy + 38, 60, COL_DIM, COL_PANEL);
  }

  const int rx = 158, rw = W - rx - 8;
  bool animating = false;
  if (cur < 0) {
    drawText(rx, 40, rw, "Nichts ausgewählt", 1, COL_TXT_SEL, COL_BG, false, 0);
    drawText(rx, 56, rw, "Titel im Menü wählen", 1, COL_DIM, COL_BG, false, 0);
  } else {
    const Track& t = lib.tracks[cur];
    String title = lib.str(t.title), artist = lib.str(t.artist), album = lib.str(t.album);
    drawText(rx, 26, rw, title, 2, COL_TXT_SEL, COL_BG, true, playerSince);
    drawText(rx, 48, rw, artist.length() ? artist : String("Unbekannt"), 1, RGB(210, 215, 230), COL_BG, true, playerSince);
    drawText(rx, 60, rw, album, 1, COL_TXT, COL_BG, true, playerSince);
    animating = textTooLong(title, 2, rw) || textTooLong(artist, 1, rw) || textTooLong(album, 1, rw);
    // kleine Infozeile
    char info[48];
    snprintf(info, sizeof(info), "%d / %d   %s", Player::queuePos() + 1, Player::queueSize(), Player::codecName());
    drawText(rx, 76, rw, info, 1, COL_DIM, COL_BG, false, 0);
    if (Player::isFavorite(cur)) drawIcon(IC_HEART, W - 18, 75, 9, COL_RED, COL_BG);
  }

  // Fortschritt
  uint32_t pos = Player::position(), dur = Player::duration();
  if (editMode == E_SEEK) pos = seekTarget;
  const int by = 102;
  bool seekFocus = focus == F_SEEK;
  if (seekFocus) canvas->drawRoundRect(rx - 4, by - 8, rw + 8, 28, 6, editMode == E_SEEK ? COL_ACCENT : COL_HL);
  canvas->fillRoundRect(rx, by, rw, 4, 2, COL_DIM);
  int fill = dur ? (int)((uint64_t)rw * min(pos, dur) / dur) : 0;
  canvas->fillRoundRect(rx, by, max(fill, 4), 4, 2, editMode == E_SEEK ? COL_ACCENT : COL_TXT_SEL);
  canvas->fillCircle(rx + fill, by + 1, seekFocus ? 4 : 3, editMode == E_SEEK ? COL_ACCENT : COL_TXT_SEL);
  String left = fmtTime(pos), right = dur ? "-" + fmtTime(dur > pos ? dur - pos : 0) : String("--:--");
  canvas->setTextSize(1);
  canvas->setTextColor(editMode == E_SEEK ? COL_ACCENT : COL_TXT);
  canvas->setCursor(rx, by + 9);
  canvas->print(left);
  canvas->setCursor(rx + rw - 6 * right.length(), by + 9);
  canvas->print(right);

  // Bedienknoepfe
  bool fav = cur >= 0 && Player::isFavorite(cur);
  RepeatMode rep = Player::repeat();
  drawControl(0, IC_SHUFFLE, Player::shuffle() ? COL_ACCENT : COL_DIM, focus == F_SHUFFLE, false);
  drawControl(1, IC_PREV, COL_TXT_SEL, focus == F_PREV, false);
  drawControl(2, (Player::active() && !Player::paused()) ? IC_PAUSE : IC_PLAY, COL_TXT_SEL, focus == F_PLAY, false);
  drawControl(3, IC_NEXT, COL_TXT_SEL, focus == F_NEXT, false);
  drawControl(4, rep == REPEAT_ONE ? IC_REPEAT1 : IC_REPEAT, rep != REPEAT_OFF ? COL_ACCENT : COL_DIM, focus == F_REPEAT, false);
  drawControl(5, IC_HEART, fav ? COL_RED : COL_DIM, focus == F_FAV, false);
  drawControl(6, IC_SPEAKER, COL_TXT_SEL, focus == F_VOL, editMode == E_VOL);

  drawHeader("Läuft gerade");
  (void)now;
  return animating;
}

static void drawOverlays() {
  uint32_t now = millis();
  if (now < volUntil) {
    int w = 200, h = 26, x = (W - w) / 2, y = H - h - 8;
    canvas->fillRoundRect(x, y, w, h, 13, COL_PANEL);
    canvas->drawRoundRect(x, y, w, h, 13, COL_DIM);
    drawIcon(IC_SPEAKER, x + 10, y + 6, 14, COL_TXT_SEL, COL_PANEL);
    int bx = x + 32, bw = w - 70;
    canvas->fillRoundRect(bx, y + 11, bw, 4, 2, COL_DIM);
    int v = Player::muted() ? 0 : Player::volume();
    canvas->fillRoundRect(bx, y + 11, max(4, bw * v / Player::VOL_MAX), 4, 2, COL_ACCENT);
    canvas->setTextSize(1);
    canvas->setTextColor(COL_TXT_SEL);
    canvas->setCursor(x + w - 30, y + 9);
    canvas->print(v);
  } else if (now < toastUntil) {
    char cp[80];
    toCp437(toastText.c_str(), cp, sizeof(cp));
    int w = min(W - 20, textWidth(cp, 1) + 24), h = 22, x = (W - w) / 2, y = H - h - 8;
    canvas->fillRoundRect(x, y, w, h, 11, COL_PANEL);
    canvas->drawRoundRect(x, y, w, h, 11, COL_DIM);
    canvas->setTextSize(1);
    canvas->setTextColor(COL_TXT_SEL);
    canvas->setCursor(x + 12, y + 7);
    canvas->print(cp);
  }
}

static bool needsAnimation = false;

void render() {
  if (views.empty()) return;
  View& v = top();
  if (v.type == VT_PLAYER) needsAnimation = renderPlayer();
  else needsAnimation = renderList(v);
  drawOverlays();
  tft.drawRGBBitmap(0, 0, canvas->getBuffer(), W, H);
  lastRender = millis();
  dirty = false;
}

static void drawMessage(const char* l1, const char* l2, const char* l3 = nullptr) {
  canvas->fillScreen(COL_BG);
  drawIcon(IC_DISC, W / 2 - 20, 22, 40, COL_HL, COL_BG);
  drawTextCentered(W / 2, 76, l1, 2, COL_TXT_SEL);
  drawTextCentered(W / 2, 102, l2, 1, COL_TXT);
  if (l3) drawTextCentered(W / 2, 118, l3, 1, COL_DIM);
  tft.drawRGBBitmap(0, 0, canvas->getBuffer(), W, H);
}

// =====================================================================
// Bibliothek einlesen
// =====================================================================
static void scanLibrary() {
  while (!lib.mount()) {
    drawMessage("Keine SD-Karte", "Bitte microSD-Karte einstecken", "(FAT32 formatiert)");
    delay(2000);
  }
  uint32_t lastDraw = 0;
  drawMessage("Bibliothek", "wird eingelesen ...");
  lib.scan([&](int n, const char* name) {
    if (millis() - lastDraw < 150) return;
    lastDraw = millis();
    char l2[48];
    snprintf(l2, sizeof(l2), "%d Titel gefunden", n);
    drawMessage("Bibliothek", l2, name);
  });
}

static void rescan() {
  Player::stop();
  scanLibrary();
  Player::reloadAfterScan();
  bigCoverFor = -2;
  views.clear();
  openMain();
  toast(countText(lib.tracks.size(), "Titel", "Titel") + " eingelesen");
}

// =====================================================================
// Bedienung
// =====================================================================
static void startTrackFromList(View& v, const Item& it) {
  uint32_t startSec = 0;
  const Track& t = lib.tracks[it.ref];
  if (t.section == SEC_HOERBUECHER || t.section == SEC_PODCASTS) {
    uint32_t rt, rs;
    if (Player::resumeInfo(t.dir, &rt, &rs) && rt == (uint32_t)it.ref) startSec = rs;
  }
  Player::play(v.tracks, it.pos, startSec);
  openPlayer();
}

static void selectItem() {
  View& v = top();
  if (v.items.empty()) return;
  Item it = v.items[v.sel];
  switch (it.kind) {
    case K_MENU:
      switch (it.ref) {
        case M_NOW:       openPlayer(); break;
        case M_ALBUMS:    openGroupList("Alben", lib.albumGroups, "Ordner Alben/ auf der Karte befüllen"); break;
        case M_ARTISTS:   openArtists(); break;
        case M_PLAYLISTS: openPlaylists(); break;
        case M_FAVORITES: openTrackList("Favoriten", Player::favoriteTracks(), "Ordner Favoriten/ oder Herz im Player"); break;
        case M_BOOKS:     openGroupList("Hörbücher", lib.bookGroups, "Ordner Hörbücher/ befüllen"); break;
        case M_PODCASTS:  openGroupList("Podcasts", lib.podcastGroups, "Ordner Podcasts/ befüllen"); break;
        case M_ALL:       openTrackList("Alle Titel", lib.allTitles, "Noch keine Musik auf der Karte"); break;
        case M_RANDOM:
          if (lib.allTitles.empty()) toast("Noch keine Musik auf der Karte");
          else { Player::playShuffled(lib.allTitles); openPlayer(); }
          break;
        case M_SETTINGS:  openSettings(); break;
      }
      break;
    case K_GROUP:      openGroup(it.ref); break;
    case K_ARTIST:     openArtist(it.ref); break;
    case K_ARTIST_ALL: openTrackList(String(lib.str(lib.artists[it.ref].name)), lib.artists[it.ref].tracks, ""); break;
    case K_PLAYLIST:   openTrackList(String(lib.str(lib.playlists[it.ref].name)), lib.playlistTracks(it.ref), "Keine Titel gefunden"); break;
    case K_TRACK:      startTrackFromList(v, it); break;
    case K_SHUFFLE_ALL: Player::playShuffled(v.tracks); openPlayer(); break;
    case K_RESUME: {
      uint32_t rt, rs;
      if (Player::resumeInfo(lib.groups[it.ref].dir, &rt, &rs)) {
        int p = 0;
        for (size_t i = 0; i < v.tracks.size(); i++) if (v.tracks[i] == rt) p = i;
        Player::play(v.tracks, p, rs);
        openPlayer();
      }
      break;
    }
    case K_SETTING:
      switch (it.ref) {
        case S_SHUFFLE: Player::setShuffle(!Player::shuffle()); break;
        case S_REPEAT:  Player::cycleRepeat(); break;
        case S_BRIGHT:
          brightIdx = (brightIdx + 1) % 4;
          setBacklight(BRIGHT[brightIdx]);
          uiPrefs.putUChar("bright", brightIdx);
          break;
        case S_SLEEP:
          sleepIdx = (sleepIdx + 1) % 4;
          uiPrefs.putUChar("sleep", sleepIdx);
          break;
        case S_WIFI:
          Netz::setEnabled(!Netz::enabled());
          toast(Netz::enabled() ? "WLAN an" : "WLAN aus");
          break;
        case S_WIFI_SETUP:
          Netz::startSetup();
          openWifiHelp();
          break;
        case S_RESCAN: rescan(); break;
        case S_HELP:   openHelp(); break;
        case S_INFO:   openInfo(); break;
      }
      break;
    case K_TEXT: break;
  }
  dirty = true;
}

static void toggleFavoriteCurrent() {
  int32_t c = Player::current();
  if (c < 0) { toast("Es läuft gerade nichts"); return; }
  switch (Player::toggleFavorite(c)) {
    case FAV_ADDED:     toast("Zu Favoriten hinzugefügt"); break;
    case FAV_REMOVED:   toast("Aus Favoriten entfernt"); break;
    case FAV_IN_FOLDER: toast("Liegt im Ordner Favoriten (am PC entfernen)"); break;
  }
}

static void toggleShuffle() {
  Player::setShuffle(!Player::shuffle());
  toast(Player::shuffle() ? "Zufall an" : "Zufall aus");
}

static void cycleRepeat() {
  Player::cycleRepeat();
  RepeatMode m = Player::repeat();
  toast(m == REPEAT_OFF ? "Wiederholen aus" : m == REPEAT_ALL ? "Alle wiederholen" : "Titel wiederholen");
}

static void changeVolume(int d) {
  Player::setVolume(Player::volume() + d);
  volUntil = millis() + 1500;
  dirty = true;
}

static void activateFocus() {
  switch (focus) {
    case F_SEEK:
      if (Player::active()) { editMode = E_SEEK; seekTarget = Player::position(); editSince = millis(); }
      break;
    case F_SHUFFLE: toggleShuffle(); break;
    case F_PREV:    Player::prev(); break;
    case F_PLAY:    Player::playPause(); break;
    case F_NEXT:    Player::next(); break;
    case F_REPEAT:  cycleRepeat(); break;
    case F_FAV:     toggleFavoriteCurrent(); break;
    case F_VOL:     editMode = E_VOL; editSince = millis(); volUntil = millis() + 1500; break;
  }
  dirty = true;
}

static void handleWheel(int d) {
  View& v = top();
  if (v.type == VT_PLAYER) {
    if (editMode == E_SEEK) {
      int32_t dur = Player::duration();
      int step = dur > 1200 ? 15 : 5;   // lange Titel/Hoerbuecher: groessere Schritte
      seekTarget = constrain(seekTarget + d * step, 0, dur > 0 ? dur - 1 : 0);
      editSince = millis();
    } else if (editMode == E_VOL) {
      changeVolume(d);
      editSince = millis();
    } else {
      focus = constrain(focus + d, 0, F_COUNT - 1);
    }
  } else {
    int n = v.items.size();
    if (n == 0) return;
    int ns = constrain(v.sel + d, 0, n - 1);
    if (ns != v.sel) { v.sel = ns; v.selSince = millis(); }
  }
  dirty = true;
}

static void handleBoot(const ButtonEvent& e) {
  View& v = top();
  if (e.type == EV_CLICK) {
    if (v.type == VT_PLAYER) {
      if (editMode == E_SEEK) { Player::seekTo(seekTarget); editMode = E_NONE; }
      else if (editMode == E_VOL) editMode = E_NONE;
      else activateFocus();
    } else selectItem();
  } else if (e.type == EV_LONG) {
    bootRepeats = 0;
    if (editMode != E_NONE) editMode = E_NONE;   // Abbrechen
    else goBack();
  } else if (e.type == EV_REPEAT) {
    if (++bootRepeats == 12) goHome();          // insgesamt ca. 2 s gehalten
  }
  dirty = true;
}

static void handleButton(const ButtonEvent& e) {
  // Tastensperre
  if (e.type == EV_COMBO_LONG && e.mask == (MASK(BTN_UP) | MASK(BTN_DOWN))) {
    locked = !locked;
    toast(locked ? "Tasten gesperrt" : "Tasten entsperrt");
    return;
  }
  if (locked) {
    if (e.type == EV_CLICK || e.type == EV_COMBO) toast("Gesperrt: Lauter + Leiser 1 s halten");
    return;
  }

  switch (e.type) {
    case EV_COMBO:
    case EV_COMBO_REPEAT:
      if (e.mask == (MASK(BTN_PLAY) | MASK(BTN_UP))) { Player::seekBy(10); toast("Vorspulen +10 s"); }
      else if (e.mask == (MASK(BTN_PLAY) | MASK(BTN_DOWN))) { Player::seekBy(-10); toast("Zurückspulen -10 s"); }
      else if (e.type == EV_COMBO) {
        if (e.mask == (MASK(BTN_BOOT) | MASK(BTN_UP))) toggleFavoriteCurrent();
        else if (e.mask == (MASK(BTN_BOOT) | MASK(BTN_PLAY))) toggleShuffle();
        else if (e.mask == (MASK(BTN_BOOT) | MASK(BTN_DOWN))) cycleRepeat();
      }
      break;
    case EV_CLICK:
    case EV_LONG:
    case EV_REPEAT:
      switch (e.btn) {
        case BTN_BOOT: handleBoot(e); break;
        case BTN_UP:   changeVolume(+1); break;
        case BTN_DOWN: changeVolume(-1); break;
        case BTN_PLAY:
          if (e.type == EV_CLICK) {
            if (e.clicks == 2) Player::next();
            else if (e.clicks >= 3) Player::prev();
            else if (!Player::active() && top().type == VT_LIST && !top().items.empty() && top().items[top().sel].kind == K_TRACK)
              startTrackFromList(top(), top().items[top().sel]);
            else Player::playPause();
          } else if (e.type == EV_LONG) {
            if (top().type == VT_PLAYER) goBack();
            else if (Player::current() >= 0) openPlayer();
            else toast("Es läuft gerade nichts");
          }
          break;
      }
      break;
    default: break;
  }
  dirty = true;
}

// =====================================================================
// setup / loop
// =====================================================================
void setup() {
  Serial.begin(115200);

  uiPrefs.begin("ui", false);
  brightIdx = uiPrefs.getUChar("bright", 3) % 4;
  sleepIdx = uiPrefs.getUChar("sleep", 1) % 4;
  ledcAttach(LCD_BL, 5000, 8);
  setBacklight(BRIGHT[brightIdx]);

  SPI.begin(LCD_SCLK, -1, LCD_MOSI, LCD_CS);
  tft.init(172, 320);
  tft.setSPISpeed(40000000);
  tft.setRotation(1);          // Querformat; 3 = um 180 Grad gedreht
  W = tft.width();
  H = tft.height();

  canvas = new GFXcanvas16(W, H);
  if (!canvas || !canvas->getBuffer()) {
    Serial.println("Kein Speicher fuer den Bildpuffer (PSRAM aktiv?)");
    while (true) delay(1000);
  }
  canvas->setTextWrap(false);
  canvas->cp437(true);
  uiBegin();
  bigCover = (uint16_t*)ps_malloc(BIG_COVER * BIG_COVER * 2);

  wheelBegin();
  buttonsBegin();

  scanLibrary();
  Player::begin();
  Netz::begin();

  openMain();
  // Erster Start: Anleitung fuer die WLAN-Einrichtung zeigen (BOOT lang = zurueck)
  if (Netz::enabled() && !Netz::configured()) openWifiHelp();
  lastInput = millis();
  render();
}

void loop() {
  uint32_t now = millis();
  bool input = false;

  // WLAN: Auftraege des Webservers ausfuehren, Meldungen anzeigen, nach Uploads neu einlesen
  Netz::loop();
  String netMsg;
  if (Netz::takeMessage(netMsg)) toast(netMsg);
  if (Netz::rescanDue() && (!Player::active() || Player::paused()) && now - lastInput > 3000) {
    Netz::rescanDone();
    rescan();
    now = millis();
  }

  ButtonEvent e;
  while (buttonsPoll(e)) {
    input = true;
    // Bildschirm aus: Rad und BOOT wecken nur, Lautstaerke und Play/Pause wirken sofort
    if (!screenOn && (e.btn == BTN_BOOT || e.type >= EV_COMBO) && e.type != EV_COMBO_LONG) continue;
    handleButton(e);
  }
  int d = takeWheelDelta();
  if (d != 0) {
    input = true;
    if (screenOn) handleWheel(d);
  }

  if (input) {
    lastInput = now;
    if (!screenOn) { screenOn = true; setBacklight(BRIGHT[brightIdx]); dirty = true; }
  } else if (screenOn && SLEEP_MS[sleepIdx] && now - lastInput > SLEEP_MS[sleepIdx]) {
    screenOn = false;
    setBacklight(0);
  }

  Player::update();
  if (Player::trackChangeCount() != lastTrackChange) {
    lastTrackChange = Player::trackChangeCount();
    playerSince = now;
    dirty = true;
  }

  // Bearbeitungsmodus im Player nach 2 s ohne Drehen beenden
  if (editMode != E_NONE && now - editSince > 2000) {
    if (editMode == E_SEEK) Player::seekTo(seekTarget);
    editMode = E_NONE;
    dirty = true;
  }

  if (!screenOn) { delay(10); return; }

  View& v = top();
  bool anim = needsAnimation;
  bool sliding = v.type == VT_LIST && v.scroll != (float)v.sel;
  if (sliding) anim = true;   // so lange neu zeichnen, bis die Liste eingerastet ist
  else if (v.type == VT_PLAYER && now - lastRender > 250) anim = true;   // Zeit im Player aktualisieren
  if (now < volUntil || now < toastUntil || (toastUntil && now - toastUntil < 100) || (volUntil && now - volUntil < 100)) anim = true;

  if ((dirty || anim) && now - lastRender >= 30) {
    // Weiches Nachgleiten: ein Schritt pro gezeichnetem Bild (nicht pro
    // Schleifendurchlauf). Vorher lief das Gleiten zwischen zwei Bildern zu
    // Ende, das letzte Bild blieb dann zwischen zwei Eintraegen stehen.
    if (sliding) {
      v.scroll += (v.sel - v.scroll) * 0.45f;
      if (fabs(v.sel - v.scroll) < 0.03f) v.scroll = v.sel;   // genau einrasten
    }
    render();
  } else delay(2);
}
