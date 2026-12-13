// ===== WLAN: Einrichtung ueber das Handy und Dateiverwaltung im Browser =====
#include "netz.h"
#include "config.h"
#include "library.h"
#include "player.h"
#include "tags.h"
#include "webseite.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <SD_MMC.h>
#include <ff.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <functional>
#include <vector>

#define AP_NAME   "MP3-Player"
#define HOST_NAME "mp3-player"     // im Browser: http://mp3-player.local

namespace Netz {

// ---------- Zustand ----------
enum Mode : uint8_t { MODE_OFF, MODE_HOME, MODE_SETUP };
enum SetupState : uint8_t { SETUP_IDLE, SETUP_CONNECTING, SETUP_OK, SETUP_FAILED };

static WebServer server(80);
static DNSServer dns;
static Preferences prefs;

static volatile Mode mode = MODE_OFF;
static volatile SetupState setupState = SETUP_IDLE;
static volatile bool wifiOn = true;
static volatile bool reqOn = false, reqOff = false, reqSetup = false;
static String homeSsid, homePass;          // gespeichertes Heimnetz (nur im Netz-Task benutzen)
static String trySsid, tryPass;            // wird gerade ausprobiert
static uint32_t tryStart = 0, apOffAt = 0;
static bool mdnsUp = false, serverUp = false, wasConnected = false;

static SemaphoreHandle_t mux;              // schuetzt die Texte unten
static String statusStr = "Aus", addrStr;
static std::vector<String> messages;

// Aenderungen auf der Karte -> Bibliothek neu einlesen, wenn Ruhe ist
static volatile bool changed = false;
static volatile bool uploading = false;
static volatile uint32_t lastChange = 0;

// ---------- Auftraege fuer das Hauptprogramm ----------
struct Job { std::function<void()> fn; SemaphoreHandle_t done; };
static QueueHandle_t jobQueue;

static void runOnMain(std::function<void()> fn) {
  Job j{fn, xSemaphoreCreateBinary()};
  Job* p = &j;
  xQueueSend(jobQueue, &p, portMAX_DELAY);
  xSemaphoreTake(j.done, portMAX_DELAY);
  vSemaphoreDelete(j.done);
}

static void setStatus(const String& s, const String& addr) {
  xSemaphoreTake(mux, portMAX_DELAY);
  statusStr = s;
  addrStr = addr;
  xSemaphoreGive(mux);
}

static void pushMessage(const String& s) {
  xSemaphoreTake(mux, portMAX_DELAY);
  if (messages.size() < 4) messages.push_back(s);
  xSemaphoreGive(mux);
}

static void markChanged() {
  changed = true;
  lastChange = millis();
}

// ---------- Hilfen ----------
static String jsonEsc(const char* s) {
  String o;
  o.reserve(strlen(s) + 8);
  for (; *s; s++) {
    uint8_t c = (uint8_t)*s;
    if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
    else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
    else o += (char)c;
  }
  return o;
}

// Pfad auf der Karte pruefen: muss mit / beginnen, kein "..", nicht im Systemordner
static bool validPath(const String& p, bool allowRoot = false) {
  if (!p.length() || p[0] != '/' || p.length() > 240) return false;
  if (!allowRoot && p == "/") return false;
  if (p.indexOf("..") >= 0 || p.indexOf('\\') >= 0 || p.indexOf("//") >= 0) return false;
  String low = p;
  low.toLowerCase();
  if (low.startsWith(SYS_DIR) && (low.length() == strlen(SYS_DIR) || low[strlen(SYS_DIR)] == '/')) return false;
  for (size_t i = 0; i < p.length(); i++) {
    char c = p[i];
    if (c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || (uint8_t)c < 0x20) return false;
  }
  return true;
}

static String parentOf(const String& p) {
  int i = p.lastIndexOf('/');
  return i <= 0 ? String("/") : p.substring(0, i);
}

static void mkdirs(const String& rel) {
  for (int i = 1; i <= (int)rel.length(); i++) {
    if (i == (int)rel.length() || rel[i] == '/') mkdir(sdPath(rel.substring(0, i).c_str()).c_str(), 0777);
  }
}

static bool isDir(const String& full) {
  struct stat st;
  return stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

static bool rmTree(const String& full) {
  if (!isDir(full)) return unlink(full.c_str()) == 0;
  DIR* d = opendir(full.c_str());
  if (d) {
    std::vector<String> names;
    while (struct dirent* e = readdir(d)) {
      if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      names.push_back(e->d_name);
    }
    closedir(d);
    for (auto& n : names) rmTree(full + "/" + n);
  }
  return rmdir(full.c_str()) == 0;
}

static const char* extOf(const char* n) {
  const char* d = strrchr(n, '.');
  return d ? d + 1 : "";
}

static bool isAudio(const char* n) {
  static const char* const E[] = {"mp3", "m4a", "aac", "flac", "wav", "ogg", "oga", "opus"};
  for (auto e : E) if (!strcasecmp(extOf(n), e)) return true;
  return false;
}

static bool isImage(const char* n) {
  const char* e = extOf(n);
  return !strcasecmp(e, "jpg") || !strcasecmp(e, "jpeg") || !strcasecmp(e, "png");
}

static bool hiddenName(const char* n) {
  return n[0] == '.' || !strcasecmp(n, "System Volume Information") || !strcasecmp(n, "$RECYCLE.BIN");
}

// Pfade, die gerade abgespielt werden, vor dem Loeschen/Ueberschreiben freigeben (im Hauptprogramm)
static void stopIfPlaying(const String& rel) {
  int32_t c = Player::current();
  if (c < 0 || !Player::active()) return;
  String cur = lib.str(lib.tracks[c].path);
  if (cur.equalsIgnoreCase(rel) || (cur.length() > rel.length() && cur[rel.length()] == '/' &&
                                    cur.substring(0, rel.length()).equalsIgnoreCase(rel))) {
    Player::stop();
    delay(300);   // Audio-Task schliesst die Datei
  }
}

// Ordner lesen (FatFs direkt: liefert Groesse ohne extra Zugriff)
struct DirEntry { String name; uint32_t size; bool dir; };

static String fatDrive() {
  static String drv;
  if (drv.length()) return drv;
  FF_DIR d;
  for (int i = 0; i < 4; i++) {
    char p[5];
    snprintf(p, sizeof(p), "%d:/", i);
    if (f_opendir(&d, p) == FR_OK) { f_closedir(&d); drv = String(i) + ":"; return drv; }
  }
  drv = "0:";
  return drv;
}

static bool readDir(const String& rel, std::vector<DirEntry>& out) {
  FF_DIR d;
  FILINFO fi;
  String p = fatDrive() + rel;
  if (f_opendir(&d, p.c_str()) != FR_OK) return false;
  while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
    if (hiddenName(fi.fname) || (fi.fattrib & (AM_HID | AM_SYS))) continue;
    out.push_back({String(fi.fname), (uint32_t)fi.fsize, (fi.fattrib & AM_DIR) != 0});
  }
  f_closedir(&d);
  return true;
}

static void sendJson(int code, const String& s) {
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json; charset=utf-8", s);
}

static void sendErr(int code, const char* msg) {
  sendJson(code, String("{\"ok\":false,\"error\":\"") + jsonEsc(msg) + "\"}");
}

static void sendOk() { sendJson(200, "{\"ok\":true}"); }

static void sendPage(const char* page) {
  size_t n = strlen(page);
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(n);
  server.send(200, "text/html; charset=utf-8", "");
  const size_t CH = 4096;
  for (size_t i = 0; i < n; i += CH) server.sendContent(page + i, min(CH, n - i));
}

static bool fromAp() {
  return mode == MODE_SETUP && server.client().localIP() == WiFi.softAPIP();
}

// ---------- Webseiten ----------
static void handleRoot() {
  if (fromAp() || !homeSsid.length()) sendPage(SETUP_PAGE);
  else sendPage(APP_PAGE);
}

static void handleNotFound() {
  // Captive Portal: jede fremde Adresse auf die Anmeldeseite umleiten (Handy oeffnet sie dann von selbst)
  if (fromAp() && server.hostHeader() != WiFi.softAPIP().toString()) {
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
    server.send(302, "text/plain", "");
    return;
  }
  server.send(404, "text/plain", "Nicht gefunden");
}

// ---------- API: WLAN-Einrichtung ----------
static void apiScan() {
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_FAILED) { WiFi.scanNetworks(true); sendJson(200, "{\"busy\":true,\"nets\":[]}"); return; }
  if (n == WIFI_SCAN_RUNNING) { sendJson(200, "{\"busy\":true,\"nets\":[]}"); return; }
  String s = "{\"busy\":false,\"nets\":[";
  std::vector<String> seen;
  bool first = true;
  for (int i = 0; i < n; i++) {
    String name = WiFi.SSID(i);
    if (!name.length()) continue;
    bool dup = false;
    for (auto& x : seen) if (x == name) dup = true;
    if (dup) continue;
    seen.push_back(name);
    if (!first) s += ',';
    first = false;
    s += "{\"s\":\"" + jsonEsc(name.c_str()) + "\",\"r\":" + String(WiFi.RSSI(i)) +
         ",\"l\":" + (WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "0" : "1") + "}";
  }
  s += "]}";
  sendJson(200, s);
  if (server.hasArg("again")) { WiFi.scanDelete(); WiFi.scanNetworks(true); }
}

static void apiWifi() {
  String ssid = server.arg("ssid"), pass = server.arg("pass");
  if (!ssid.length() || ssid.length() > 32 || pass.length() > 63) { sendErr(400, "Name oder Passwort ungültig"); return; }
  trySsid = ssid;
  tryPass = pass;
  tryStart = millis();
  setupState = SETUP_CONNECTING;
  sendOk();
  delay(50);
  WiFi.disconnect(false);
  WiFi.begin(trySsid.c_str(), trySsid.length() ? tryPass.c_str() : nullptr);
}

static void apiWifiStatus() {
  const char* st = setupState == SETUP_CONNECTING ? "connecting" : setupState == SETUP_OK ? "ok" :
                   setupState == SETUP_FAILED ? "failed" : "idle";
  String ip = WiFi.isConnected() ? WiFi.localIP().toString() : String("");
  sendJson(200, String("{\"state\":\"") + st + "\",\"ssid\":\"" + jsonEsc(trySsid.c_str()) + "\",\"ip\":\"" + ip +
                "\",\"host\":\"" HOST_NAME ".local\"}");
}

// ---------- API: Dateien ----------
static void apiInfo() {
  uint64_t total = SD_MMC.totalBytes(), used = SD_MMC.usedBytes();
  String ip = WiFi.isConnected() ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  String s = "{\"total\":" + String((double)total, 0) + ",\"used\":" + String((double)used, 0) +
             ",\"ssid\":\"" + jsonEsc(homeSsid.c_str()) + "\",\"ip\":\"" + ip + "\",\"host\":\"" HOST_NAME ".local\"" +
             ",\"pending\":" + (changed ? "true" : "false") + "}";
  sendJson(200, s);
}

static void apiList() {
  String path = server.arg("path");
  if (!validPath(path, true)) { sendErr(400, "Ungültiger Pfad"); return; }
  std::vector<DirEntry> ents;
  if (!readDir(path, ents)) { sendErr(404, "Ordner nicht gefunden"); return; }
  std::sort(ents.begin(), ents.end(), [](const DirEntry& a, const DirEntry& b) {
    if (a.dir != b.dir) return a.dir;
    return Library::cmpFold(a.name.c_str(), b.name.c_str()) < 0;
  });
  String s = "{\"path\":\"" + jsonEsc(path.c_str()) + "\",\"items\":[";
  s.reserve(64 * ents.size() + 64);
  for (size_t i = 0; i < ents.size(); i++) {
    if (i) s += ',';
    s += "{\"n\":\"" + jsonEsc(ents[i].name.c_str()) + "\",\"d\":" + (ents[i].dir ? "1" : "0") +
         ",\"s\":" + String(ents[i].size) + "}";
  }
  s += "]}";
  sendJson(200, s);
}

// Titel, Interpret usw. aus den Tags aller Audiodateien eines Ordners
static void apiTags() {
  String path = server.arg("path");
  if (!validPath(path, true)) { sendErr(400, "Ungültiger Pfad"); return; }
  std::vector<DirEntry> ents;
  if (!readDir(path, ents)) { sendErr(404, "Ordner nicht gefunden"); return; }
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json; charset=utf-8", "");
  server.sendContent("{");
  bool first = true;
  int n = 0;
  for (auto& e : ents) {
    if (e.dir || !isAudio(e.name.c_str()) || ++n > 300) continue;
    String rel = (path == "/" ? String("") : path) + "/" + e.name;
    TagInfo t;
    if (!readTags(sdPath(rel.c_str()).c_str(), t)) continue;
    String s = first ? "" : ",";
    first = false;
    s += "\"" + jsonEsc(e.name.c_str()) + "\":{\"t\":\"" + jsonEsc(t.title.c_str()) + "\",\"a\":\"" +
         jsonEsc(t.artist.c_str()) + "\",\"al\":\"" + jsonEsc(t.album.c_str()) + "\",\"n\":" + String(t.track) +
         ",\"c\":" + (t.coverKind != COVER_NONE ? "1" : "0") + "}";
    server.sendContent(s);
  }
  server.sendContent("}");
  server.sendContent("");
}

static void sendImage(uint8_t* data, uint32_t len) {
  const char* type = (len > 3 && data[0] == 0x89 && data[1] == 'P') ? "image/png" : "image/jpeg";
  server.sendHeader("Cache-Control", "max-age=300");
  server.setContentLength(len);
  server.send(200, type, "");
  const uint32_t CH = 8192;
  for (uint32_t i = 0; i < len; i += CH) server.sendContent((const char*)data + i, min(CH, len - i));
}

// Coverbild: Datei (Titel) oder Ordner. Ordner: cover.jpg & Co., sonst eingebettet im ersten Titel
static bool coverFromAudio(const String& rel) {
  String full = sdPath(rel.c_str());
  TagInfo t;
  if (!readTags(full.c_str(), t) || t.coverKind == COVER_NONE) return false;
  uint32_t len = 0;
  uint8_t* data = loadCoverBytes(full.c_str(), t, &len, 8u << 20);
  if (!data) return false;
  sendImage(data, len);
  tagFree(data);
  return true;
}

static bool coverFromDir(const String& rel, int depth) {
  std::vector<DirEntry> ents;
  if (!readDir(rel, ents)) return false;
  static const char* const NAMES[] = {"cover", "folder", "front", "album", "albumart"};
  String base = rel == "/" ? String("") : rel;
  for (auto nm : NAMES) {
    for (auto& e : ents) {
      if (e.dir || !isImage(e.name.c_str())) continue;
      String stem = e.name.substring(0, e.name.lastIndexOf('.'));
      if (!stem.equalsIgnoreCase(nm)) continue;
      File f = SD_MMC.open(base + "/" + e.name);
      if (!f) continue;
      server.sendHeader("Cache-Control", "max-age=300");
      server.streamFile(f, isImage(e.name.c_str()) && !strcasecmp(extOf(e.name.c_str()), "png") ? "image/png" : "image/jpeg");
      f.close();
      return true;
    }
  }
  int tries = 0;
  for (auto& e : ents) {
    if (!e.dir && isAudio(e.name.c_str())) {
      if (coverFromAudio(base + "/" + e.name)) return true;
      if (++tries >= 2) break;
    }
  }
  if (depth < 1) {
    for (auto& e : ents) if (e.dir && coverFromDir(base + "/" + e.name, depth + 1)) return true;
  }
  return false;
}

static void apiCover() {
  String path = server.arg("path");
  if (!validPath(path)) { server.send(400, "text/plain", ""); return; }
  bool ok = isDir(sdPath(path.c_str())) ? coverFromDir(path, 0) : coverFromAudio(path);
  if (!ok) server.send(404, "text/plain", "");
}

static void apiFile() {
  String path = server.arg("path");
  if (!validPath(path)) { server.send(400, "text/plain", ""); return; }
  File f = SD_MMC.open(path);
  if (!f || f.isDirectory()) { server.send(404, "text/plain", "Nicht gefunden"); return; }
  const char* e = extOf(path.c_str());
  const char* type = !strcasecmp(e, "mp3") ? "audio/mpeg" : !strcasecmp(e, "m4a") || !strcasecmp(e, "aac") ? "audio/mp4" :
                     !strcasecmp(e, "flac") ? "audio/flac" : !strcasecmp(e, "wav") ? "audio/wav" :
                     !strcasecmp(e, "ogg") || !strcasecmp(e, "oga") || !strcasecmp(e, "opus") ? "audio/ogg" :
                     isImage(path.c_str()) ? "image/jpeg" : "application/octet-stream";
  if (server.hasArg("dl")) {
    String name = path.substring(path.lastIndexOf('/') + 1);
    name.replace("\"", "");
    server.sendHeader("Content-Disposition", "attachment; filename=\"" + name + "\"");
  }
  server.streamFile(f, type);
  f.close();
}

static void apiMkdir() {
  String path = server.arg("path");
  if (!validPath(path)) { sendErr(400, "Ungültiger Name"); return; }
  mkdirs(path);
  if (!isDir(sdPath(path.c_str()))) { sendErr(500, "Ordner konnte nicht angelegt werden"); return; }
  markChanged();
  sendOk();
}

static void apiDelete() {
  String path = server.arg("path");
  // Die Bereichsordner selbst (z.B. /Alben) bleiben stehen
  if (!validPath(path) || (path.lastIndexOf('/') == 0 && isDir(sdPath(path.c_str())))) { sendErr(400, "Dieser Ordner kann nicht gelöscht werden"); return; }
  bool ok = false;
  runOnMain([&] {
    stopIfPlaying(path);
    ok = rmTree(sdPath(path.c_str()));
  });
  markChanged();
  if (ok) sendOk();
  else sendErr(500, "Löschen fehlgeschlagen");
}

static void apiRename() {
  String from = server.arg("from"), to = server.arg("to");
  if (!validPath(from) || !validPath(to)) { sendErr(400, "Ungültiger Name"); return; }
  if (from.lastIndexOf('/') == 0 && isDir(sdPath(from.c_str()))) { sendErr(400, "Dieser Ordner kann nicht umbenannt werden"); return; }
  struct stat st;
  if (stat(sdPath(to.c_str()).c_str(), &st) == 0 && !from.equalsIgnoreCase(to)) { sendErr(409, "Name ist schon vergeben"); return; }
  bool ok = false;
  runOnMain([&] {
    stopIfPlaying(from);
    mkdirs(parentOf(to));
    ok = rename(sdPath(from.c_str()).c_str(), sdPath(to.c_str()).c_str()) == 0;
  });
  markChanged();
  if (ok) sendOk();
  else sendErr(500, "Umbenennen fehlgeschlagen");
}

static void apiRescan() {
  markChanged();
  lastChange = millis() - 10000;
  sendOk();
}

// ---------- Hochladen ----------
// Jede Datei kommt als eigene Anfrage: POST /api/upload?path=/Alben/Name/01 Titel.mp3
// Sie wird erst als .part geschrieben und am Ende umbenannt.
static FILE* upFile = nullptr;
static String upPath, upTmp, upErr;
static char* upBuf = nullptr;
static const size_t UP_BUF = 32 * 1024;

static void uploadData() {
  HTTPUpload& u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    upErr = "";
    if (upFile) { fclose(upFile); upFile = nullptr; }
    upPath = server.arg("path");
    uploading = true;
    lastChange = millis();
    if (!validPath(upPath) || (upPath.lastIndexOf('/') == 0 && !(upPath.endsWith(".m3u") || upPath.endsWith(".m3u8")))) {
      // Direkt auf die Kartenwurzel nur Playlist-Dateien, sonst immer in einen Bereichsordner
      upErr = "Ungültiger Zielpfad";
      return;
    }
    mkdirs(parentOf(upPath));
    upTmp = sdPath((upPath + ".part").c_str());
    upFile = fopen(upTmp.c_str(), "wb");
    if (!upFile) { upErr = "Datei konnte nicht angelegt werden"; return; }
    if (!upBuf) upBuf = (char*)heap_caps_malloc(UP_BUF, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (upBuf) setvbuf(upFile, upBuf, _IOFBF, UP_BUF);
  } else if (u.status == UPLOAD_FILE_WRITE) {
    lastChange = millis();
    if (upFile && !upErr.length() && fwrite(u.buf, 1, u.currentSize, upFile) != u.currentSize) upErr = "Karte voll oder Schreibfehler";
  } else if (u.status == UPLOAD_FILE_END) {
    if (upFile) {
      if (fclose(upFile) != 0 && !upErr.length()) upErr = "Karte voll oder Schreibfehler";
      upFile = nullptr;
      if (upErr.length()) remove(upTmp.c_str());
      else {
        String fin = sdPath(upPath.c_str());
        runOnMain([&] {
          stopIfPlaying(upPath);   // gleiche Datei wird ueberschrieben
          remove(fin.c_str());
          if (rename(upTmp.c_str(), fin.c_str()) != 0) { upErr = "Umbenennen fehlgeschlagen"; remove(upTmp.c_str()); }
        });
        markChanged();
      }
    }
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    if (upFile) { fclose(upFile); upFile = nullptr; remove(upTmp.c_str()); }
    upErr = "Abgebrochen";
  }
}

static void uploadDone() {
  uploading = false;
  lastChange = millis();
  if (upErr.length()) sendErr(500, upErr.c_str());
  else if (!upPath.length()) sendErr(400, "Keine Datei");
  else sendOk();
  upPath = "";
}

// ---------- WLAN steuern (nur im Netz-Task) ----------
static void startServer() {
  if (serverUp) return;
  server.begin();
  serverUp = true;
}

static void stopAll() {
  if (mdnsUp) { MDNS.end(); mdnsUp = false; }
  dns.stop();
  if (serverUp) { server.stop(); serverUp = false; }
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  mode = MODE_OFF;
  wasConnected = false;
  setStatus("Aus", "");
}

static void startHome() {
  if (mode == MODE_SETUP) { dns.stop(); WiFi.softAPdisconnect(true); }
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOST_NAME);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(true);               // Modem-Schlaf: spart Akku, Webseite bleibt erreichbar
  WiFi.begin(homeSsid.c_str(), homePass.length() ? homePass.c_str() : nullptr);
  startServer();
  mode = MODE_HOME;
  wasConnected = false;
  setStatus("Verbinde mit " + homeSsid, "");
}

static void startAp() {
  if (mdnsUp) { MDNS.end(); mdnsUp = false; }
  WiFi.disconnect(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_NAME);
  delay(100);
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dns.start(53, "*", WiFi.softAPIP());
  WiFi.scanDelete();
  WiFi.scanNetworks(true);
  startServer();
  mode = MODE_SETUP;
  setupState = SETUP_IDLE;
  apOffAt = 0;
  setStatus("Einrichten: WLAN \"" AP_NAME "\"", "");
  pushMessage("WLAN \"" AP_NAME "\" offen");
}

static void startMdns() {
  if (mdnsUp) return;
  if (MDNS.begin(HOST_NAME)) {
    MDNS.addService("http", "tcp", 80);
    mdnsUp = true;
  }
}

static void checkWifi() {
  static uint32_t last = 0;
  uint32_t now = millis();
  if (now - last < 300) return;
  last = now;

  if (mode == MODE_SETUP) {
    if (setupState == SETUP_CONNECTING) {
      wl_status_t st = WiFi.status();
      if (st == WL_CONNECTED) {
        homeSsid = trySsid;
        homePass = tryPass;
        prefs.putString("ssid", homeSsid);
        prefs.putString("pass", homePass);
        setupState = SETUP_OK;
        startMdns();
        apOffAt = now + 90000;      // Handy hat noch Zeit, das Ergebnis anzuzeigen
        String ip = WiFi.localIP().toString();
        setStatus(ip, "http://" + ip);
        pushMessage("WLAN verbunden: " + ip);
      } else if (now - tryStart > 20000 || st == WL_CONNECT_FAILED) {
        setupState = SETUP_FAILED;
        WiFi.disconnect(false);
        pushMessage("WLAN: Verbindung fehlgeschlagen");
      }
    }
    if (apOffAt && (int32_t)(now - apOffAt) > 0) {
      apOffAt = 0;
      startHome();
    }
    return;
  }

  if (mode == MODE_HOME) {
    bool c = WiFi.isConnected();
    if (c && !wasConnected) {
      startMdns();
      String ip = WiFi.localIP().toString();
      setStatus(ip, "http://" + ip);
      pushMessage("WLAN: " + ip);
    } else if (!c && wasConnected) {
      setStatus("Verbinde mit " + homeSsid, "");
    }
    wasConnected = c;
  }
}

static void netTask(void*) {
  prefs.begin("wifi", false);
  homeSsid = prefs.getString("ssid", "");
  homePass = prefs.getString("pass", "");
  wifiOn = prefs.getBool("on", true);

  server.on("/", HTTP_GET, handleRoot);
  server.on("/app", HTTP_GET, [] { sendPage(APP_PAGE); });
  server.on("/einrichten", HTTP_GET, [] { sendPage(SETUP_PAGE); });
  server.on("/api/scan", HTTP_GET, apiScan);
  server.on("/api/wifi", HTTP_POST, apiWifi);
  server.on("/api/wifistatus", HTTP_GET, apiWifiStatus);
  server.on("/api/info", HTTP_GET, apiInfo);
  server.on("/api/list", HTTP_GET, apiList);
  server.on("/api/tags", HTTP_GET, apiTags);
  server.on("/api/cover", HTTP_GET, apiCover);
  server.on("/api/file", HTTP_GET, apiFile);
  server.on("/api/mkdir", HTTP_POST, apiMkdir);
  server.on("/api/delete", HTTP_POST, apiDelete);
  server.on("/api/rename", HTTP_POST, apiRename);
  server.on("/api/rescan", HTTP_POST, apiRescan);
  server.on("/api/upload", HTTP_POST, uploadDone, uploadData);
  server.onNotFound(handleNotFound);

  if (wifiOn) {
    if (homeSsid.length()) startHome();
    else startAp();          // erster Start: Einrichtung ueber das Handy
  }

  for (;;) {
    if (reqOff) { reqOff = false; reqSetup = false; if (mode != MODE_OFF) stopAll(); }
    if (reqOn)  { reqOn = false; if (mode == MODE_OFF) { if (homeSsid.length()) startHome(); else startAp(); } }
    if (reqSetup) { reqSetup = false; startAp(); }
    if (mode == MODE_SETUP) dns.processNextRequest();
    if (serverUp) server.handleClient();
    checkWifi();
    vTaskDelay(mode == MODE_OFF ? pdMS_TO_TICKS(50) : 2);
  }
}

// ---------- Schnittstelle ----------
void begin() {
  mux = xSemaphoreCreateMutex();
  jobQueue = xQueueCreate(4, sizeof(Job*));
  {
    Preferences p;
    p.begin("wifi", true);
    wifiOn = p.getBool("on", true);
    p.end();
  }
  // Kern 0 (wie der WLAN-Treiber), niedrige Prioritaet: Rad und Audio gehen vor
  xTaskCreatePinnedToCore(netTask, "netz", 12288, nullptr, 1, nullptr, 0);
}

void loop() {
  Job* j;
  while (jobQueue && xQueueReceive(jobQueue, &j, 0) == pdTRUE) {
    j->fn();
    xSemaphoreGive(j->done);
  }
}

bool enabled() { return wifiOn; }

void setEnabled(bool on) {
  if (on == wifiOn) return;
  wifiOn = on;
  Preferences p;
  p.begin("wifi", false);
  p.putBool("on", on);
  p.end();
  if (on) reqOn = true;
  else reqOff = true;
}

void startSetup() {
  if (!wifiOn) setEnabled(true);
  reqSetup = true;
}

bool inSetup() { return mode == MODE_SETUP; }
bool configured() {
  Preferences p;
  p.begin("wifi", true);
  bool c = p.getString("ssid", "").length() > 0;
  p.end();
  return c;
}

String statusText() {
  xSemaphoreTake(mux, portMAX_DELAY);
  String s = wifiOn ? statusStr : String("Aus");
  xSemaphoreGive(mux);
  return s;
}

String address() {
  xSemaphoreTake(mux, portMAX_DELAY);
  String s = addrStr;
  xSemaphoreGive(mux);
  return s;
}

bool rescanDue() { return changed && !uploading && millis() - lastChange > 4000; }
void rescanDone() { changed = false; }

bool takeMessage(String& out) {
  if (!mux) return false;
  xSemaphoreTake(mux, portMAX_DELAY);
  bool any = !messages.empty();
  if (any) { out = messages.front(); messages.erase(messages.begin()); }
  xSemaphoreGive(mux);
  return any;
}

}  // namespace Netz
