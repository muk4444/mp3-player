// ===== Musikbibliothek auf der microSD-Karte =====
#include "library.h"
#include "config.h"
#include "tags.h"
#include "cover.h"
#include <SD_MMC.h>
#include <ff.h>
#include <sys/stat.h>
#include <algorithm>
#include <map>
#include <string>
#include <unordered_set>

Library lib;

#ifndef SD_MOUNT
#define SD_MOUNT "/sdcard"   // Einhaengepunkt der Karte
#endif
static const char* MOUNT = SD_MOUNT;

String sdPath(const char* rel) {
  String s(MOUNT);
  s += rel;
  return s;
}

// Ordnernamen der Bereiche. Mehrere Schreibweisen sind erlaubt, die erste wird angelegt.
static const char* const SECTION_NAMES[SEC_SONSTIGE][3] = {
  {"Alben", "Album", nullptr},
  {"Künstler", "Kuenstler", "Interpreten"},
  {"Playlisten", "Playlists", nullptr},
  {"Favoriten", "Favorites", nullptr},
  {"Hörbücher", "Hoerbuecher", "Hörspiele"},
  {"Podcasts", "Podcast", nullptr},
};

static const char* const AUDIO_EXT[] = {"mp3", "m4a", "aac", "flac", "wav", "ogg", "oga", "opus"};
static const char* const COVER_NAMES[] = {"cover", "folder", "front", "album", "albumart", "albumartsmall"};

static const char* README_TEXT =
  "MP3-Player - so kommt Musik auf die Karte\r\n"
  "==========================================\r\n\r\n"
  "Einfach Dateien oder ganze Ordner in den passenden Ordner ziehen:\r\n\r\n"
  "  Alben\\        ein Unterordner pro Album (z.B. Alben\\Abbey Road\\)\r\n"
  "  Künstler\\     ein Unterordner pro Künstler, gern mit Album-Unterordnern\r\n"
  "  Playlisten\\   .m3u/.m3u8-Dateien oder ein Unterordner pro Playlist\r\n"
  "  Favoriten\\    Lieblingslieder einfach hineinziehen\r\n"
  "  Hörbücher\\    ein Ordner pro Buch - der Player merkt sich die Stelle\r\n"
  "  Podcasts\\     ein Ordner pro Podcast - der Player merkt sich die Stelle\r\n\r\n"
  "Formate: MP3, M4A/AAC, FLAC, WAV, OGG (Vorbis) und OPUS, bis 48 kHz.\r\n"
  "Nicht möglich: WMA, Apple Lossless (ALAC), AIFF, APE, DSD, kopiergeschützte Dateien.\r\n"
  "Hörbücher als .m4b bitte in .m4a umbenennen.\r\n\r\n"
  "Cover: im Lied eingebettet, oder als cover.jpg / folder.jpg / front.jpg (oder .png) im Ordner.\r\n\r\n"
  "Den versteckten Ordner .mp3player nicht löschen (sonst liest der Player alles neu ein).\r\n"
  "Die Karte muss FAT32 formatiert sein (bei 32 GB ist sie das ab Werk).\r\n";

// ---------- Text-Hilfen ----------
static uint32_t foldNext(const char*& p) {
  // Naechstes Zeichen (UTF-8) als kleingeschriebener Grundbuchstabe
  uint8_t c = (uint8_t)*p;
  if (!c) return 0;
  uint32_t cp;
  if (c < 0x80) { p++; cp = c; }
  else if ((c & 0xE0) == 0xC0 && p[1]) { cp = ((c & 0x1F) << 6) | (p[1] & 0x3F); p += 2; }
  else if ((c & 0xF0) == 0xE0 && p[1] && p[2]) { cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3; }
  else if ((c & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) { cp = 0x10000; p += 4; }
  else { p++; cp = c; }
  if (cp >= 'A' && cp <= 'Z') return cp + 32;
  if (cp >= 0xC0 && cp <= 0xFF) {
    static const char MAP[] = "aaaaaaaceeeeiiiidnooooo*ouuuuytsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    return (uint8_t)MAP[cp - 0xC0];
  }
  return cp;
}

int Library::cmpFold(const char* a, const char* b) {
  for (;;) {
    uint32_t x = foldNext(a), y = foldNext(b);
    if (x != y) return x < y ? -1 : 1;
    if (!x) return 0;
  }
}

static bool eqFold(const char* a, const char* b) { return Library::cmpFold(a, b) == 0; }

static const char* extOf(const char* name) {
  const char* d = strrchr(name, '.');
  return d ? d + 1 : "";
}

static bool hasExt(const char* name, const char* const* list, size_t n) {
  const char* e = extOf(name);
  for (size_t i = 0; i < n; i++) if (!strcasecmp(e, list[i])) return true;
  return false;
}

static uint32_t hashLower(const char* s, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n && s[i]; i++) {
    uint8_t c = (uint8_t)s[i];
    if (c >= 'A' && c <= 'Z') c += 32;
    h ^= c; h *= 16777619u;
  }
  return h;
}

uint32_t Library::addStr(const char* s, size_t n) {
  if (!s || !*s || n == 0) return 0;
  if (n == (size_t)-1) n = strlen(s);
  uint32_t off = pool.size();
  pool.insert(pool.end(), s, s + n);
  pool.push_back('\0');
  return off;
}

// ---------- Einhaengen ----------
bool Library::mount() {
  if (isMounted) return true;
  SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0, SD_D1, SD_D2, SD_D3);
  // Erst mit 40 MHz versuchen, sonst mit 20 MHz
  if (!SD_MMC.begin(MOUNT, false, false, 40000, 8)) {
    SD_MMC.end();
    if (!SD_MMC.begin(MOUNT, false, false, 20000, 8)) return false;
  }
  // FatFs-Laufwerksnummer der Karte herausfinden (fuer schnelles Ordnerlesen)
  FF_DIR d;
  strcpy(drv, "0:");
  for (int i = 0; i < 4; i++) {
    char p[5];
    snprintf(p, sizeof(p), "%d:/", i);
    if (f_opendir(&d, p) == FR_OK) {
      f_closedir(&d);
      snprintf(drv, sizeof(drv), "%d:", i);
      break;
    }
  }
  isMounted = true;

  // Ordnerstruktur anlegen, falls sie fehlt
  for (int s = 0; s < SEC_SONSTIGE; s++) {
    bool found = false;
    for (int k = 0; k < 3 && SECTION_NAMES[s][k] && !found; k++) {
      found = SD_MMC.exists(String("/") + SECTION_NAMES[s][k]);
    }
    if (!found) SD_MMC.mkdir(String("/") + SECTION_NAMES[s][0]);
  }
  SD_MMC.mkdir(SYS_DIR);
  SD_MMC.mkdir(SYS_DIR "/thumbs");
  for (int i = 0; i < 16; i++) {
    char p[40];
    snprintf(p, sizeof(p), SYS_DIR "/thumbs/%X", i);
    SD_MMC.mkdir(p);
  }
  if (!SD_MMC.exists("/LIESMICH.txt")) {
    File f = SD_MMC.open("/LIESMICH.txt", FILE_WRITE);
    if (f) { f.print(README_TEXT); f.close(); }
  }
  return true;
}

// ---------- Coverbilder ----------
static std::unordered_set<uint32_t> thumbSet;

static String thumbPath(uint32_t key) {
  char p[64];
  snprintf(p, sizeof(p), "%s" SYS_DIR "/thumbs/%X/%08lX.565", MOUNT, (unsigned)(key >> 28), (unsigned long)key);
  return String(p);
}

bool Library::thumbExists(uint32_t key) { return thumbSet.count(key) > 0; }

void Library::writeThumb(uint32_t key, uint8_t* data, uint32_t len) {
  static uint16_t buf[THUMB * THUMB];
  FILE* f = fopen(thumbPath(key).c_str(), "wb");
  if (!f) return;
  // Bei einem nicht lesbaren Bild eine leere Datei schreiben: dann wird es nicht jedes Mal neu versucht
  if (data && decodeCover(data, len, buf, THUMB)) fwrite(buf, 2, THUMB * THUMB, f);
  fclose(f);
  thumbSet.insert(key);
}

bool Library::loadThumb(uint32_t key, uint16_t* out) {
  if (!key) return false;
  FILE* f = fopen(thumbPath(key).c_str(), "rb");
  if (!f) return false;
  bool ok = fread(out, 2, THUMB * THUMB, f) == THUMB * THUMB;
  fclose(f);
  return ok;
}

static uint8_t* readWholeFile(const char* full, uint32_t* len, uint32_t maxLen) {
  *len = 0;
  FILE* f = fopen(full, "rb");
  if (!f) return nullptr;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t* b = nullptr;
  if (n > 0 && (uint32_t)n <= maxLen) {
    b = (uint8_t*)tagAlloc(n + 1);
    if (b && fread(b, 1, n, f) != (size_t)n) { tagFree(b); b = nullptr; }
    if (b) { b[n] = 0; *len = n; }
  }
  fclose(f);
  return b;
}

static const uint32_t MAX_COVER_BYTES = 12u << 20;

bool Library::loadBigCover(uint32_t ti, uint16_t* out, int n) {
  if (ti >= tracks.size()) return false;
  const Track& t = tracks[ti];
  uint8_t* data = nullptr;
  uint32_t len = 0;
  if (t.embCover) {
    String full = sdPath(str(t.path));
    TagInfo tags;
    if (readTags(full.c_str(), tags)) data = loadCoverBytes(full.c_str(), tags, &len, MAX_COVER_BYTES);
  }
  if (!data && dirs[t.dir].coverPath) {
    data = readWholeFile(sdPath(str(dirs[t.dir].coverPath)).c_str(), &len, MAX_COVER_BYTES);
  }
  if (!data) return false;
  bool ok = decodeCover(data, len, out, n);
  tagFree(data);
  return ok;
}

// ---------- Index auf der Karte ----------
struct OldEntry {
  uint32_t hash;
  uint32_t size, mtime, emb;
  uint16_t track, disc;
  const char *title, *artist, *album, *aa, *path;
};
static char* oldBuf = nullptr;
static std::vector<OldEntry> oldEntries;
static int reused = 0, parsed = 0, scanned = 0;

void Library::loadIndex() {
  oldEntries.clear();
  if (oldBuf) { tagFree(oldBuf); oldBuf = nullptr; }
  uint32_t len;
  oldBuf = (char*)readWholeFile(sdPath(SYS_DIR "/index.tsv").c_str(), &len, 32u << 20);
  if (!oldBuf) return;
  char* p = oldBuf;
  char* end = oldBuf + len;
  char* nl = (char*)memchr(p, '\n', end - p);
  if (!nl || strncmp(p, "MP3IDX1", 7) != 0) return;
  p = nl + 1;
  while (p < end) {
    nl = (char*)memchr(p, '\n', end - p);
    if (!nl) break;
    *nl = 0;
    char* f[10];
    int n = 0;
    f[n++] = p;
    for (char* q = p; *q && n < 10; q++) if (*q == '\t') { *q = 0; f[n++] = q + 1; }
    if (n == 10) {
      OldEntry e;
      e.size = strtoul(f[0], nullptr, 10);
      e.mtime = strtoul(f[1], nullptr, 10);
      e.emb = strtoul(f[2], nullptr, 16);
      e.track = atoi(f[3]);
      e.disc = atoi(f[4]);
      e.title = f[5]; e.artist = f[6]; e.album = f[7]; e.aa = f[8]; e.path = f[9];
      e.hash = hashLower(e.path, strlen(e.path));
      oldEntries.push_back(e);
    }
    p = nl + 1;
  }
  std::sort(oldEntries.begin(), oldEntries.end(), [](const OldEntry& a, const OldEntry& b) { return a.hash < b.hash; });
}

void Library::saveIndex() {
  String tmp = sdPath(SYS_DIR "/index.tmp");
  String fin = sdPath(SYS_DIR "/index.tsv");
  FILE* f = fopen(tmp.c_str(), "wb");
  if (!f) return;
  static char wbuf[4096];
  setvbuf(f, wbuf, _IOFBF, sizeof(wbuf));
  fputs("MP3IDX1\n", f);
  for (const Track& t : tracks) {
    fprintf(f, "%lu\t%lu\t%lx\t%u\t%u\t%s\t%s\t%s\t%s\t%s\n",
            (unsigned long)t.size, (unsigned long)t.mtime, (unsigned long)t.embCover, t.trackNo, t.discNo,
            str(t.title), str(t.artist), str(t.album), str(t.albumArtist), str(t.path));
  }
  fclose(f);
  remove(fin.c_str());
  rename(tmp.c_str(), fin.c_str());
}

// ---------- Karte durchsuchen ----------
struct Entry {
  std::string name;
  uint32_t size, mtime;
  bool dir;
};

static int sectionOf(const char* name) {
  for (int s = 0; s < SEC_SONSTIGE; s++)
    for (int k = 0; k < 3 && SECTION_NAMES[s][k]; k++)
      if (eqFold(name, SECTION_NAMES[s][k])) return s;
  return SEC_SONSTIGE;
}

static bool skipName(const char* n, uint8_t attr) {
  if (n[0] == '.' || (attr & (AM_HID | AM_SYS))) return true;    // ._datei (Mac), versteckte Dateien
  if (!strcasecmp(n, "System Volume Information") || !strcasecmp(n, "$RECYCLE.BIN")) return true;
  return false;
}

void Library::walk(const char* rel, int32_t parent, uint8_t section, int depth,
                   std::function<void(int, const char*)>& progress) {
  if (depth > 10) return;
  // Ordner komplett einlesen (FatFs direkt: liefert Groesse und Datum ohne extra Zugriff)
  std::vector<Entry> entries;
  {
    String fp = String(drv) + (rel[0] ? rel : "/");
    FF_DIR d;
    FILINFO fi;
    if (f_opendir(&d, fp.c_str()) != FR_OK) return;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
      if (skipName(fi.fname, fi.fattrib)) continue;
      entries.push_back({fi.fname, (uint32_t)fi.fsize, (uint32_t)fi.fdate << 16 | fi.ftime, (fi.fattrib & AM_DIR) != 0});
    }
    f_closedir(&d);
  }

  uint32_t dirId = dirs.size();
  Dir dr{};
  dr.path = addStr(rel[0] ? rel : "/");
  dr.parent = parent;
  dr.section = section;
  dr.depth = depth;

  // Ordnerbild suchen: bekannte Namen zuerst, sonst irgendein Bild
  static const char* const IMG_EXT[] = {"jpg", "jpeg", "png"};
  int best = -1, bestRank = 999;
  for (size_t i = 0; i < entries.size(); i++) {
    const Entry& e = entries[i];
    if (e.dir || !hasExt(e.name.c_str(), IMG_EXT, 3)) continue;
    std::string base = e.name.substr(0, e.name.rfind('.'));
    int rank = 100;
    for (size_t k = 0; k < sizeof(COVER_NAMES) / sizeof(COVER_NAMES[0]); k++)
      if (!strcasecmp(base.c_str(), COVER_NAMES[k])) { rank = k; break; }
    if (rank == 100 && !strncasecmp(base.c_str(), "albumart", 8)) rank = 50;
    if (rank < bestRank) { best = i; bestRank = rank; }
  }
  if (best >= 0 && depth >= 1) {
    std::string ip = std::string(rel) + "/" + entries[best].name;
    dr.coverPath = addStr(ip.c_str());
    uint32_t h = fnv1a(ip.data(), ip.size());
    h = fnv1a(&entries[best].size, 4, h);
    h = fnv1a(&entries[best].mtime, 4, h);
    dr.coverKey = h ? h : 1;
  } else if (parent >= 0 && dirs[parent].depth >= 2) {
    // Unterordner wie "CD1" bekommen das Bild des Albumordners
    dr.coverKey = dirs[parent].coverKey;
    dr.coverPath = dirs[parent].coverPath;
  }
  dirs.push_back(dr);

  std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return Library::cmpFold(a.name.c_str(), b.name.c_str()) < 0; });

  for (const Entry& e : entries) {
    if (e.dir) continue;
    std::string fp = std::string(rel) + "/" + e.name;
    if (hasExt(e.name.c_str(), AUDIO_EXT, sizeof(AUDIO_EXT) / sizeof(AUDIO_EXT[0]))) {
      scanned++;
      progress(scanned, e.name.c_str());
      addFile(fp.c_str(), e.size, e.mtime, dirId, section);
    } else if (section == SEC_PLAYLISTEN && (!strcasecmp(extOf(e.name.c_str()), "m3u") || !strcasecmp(extOf(e.name.c_str()), "m3u8"))) {
      Playlist pl;
      pl.path = addStr(fp.c_str());
      pl.name = addStr(e.name.c_str(), e.name.rfind('.'));
      pl.group = -1;
      playlists.push_back(pl);
    }
  }
  for (const Entry& e : entries) {
    if (!e.dir) continue;
    std::string fp = std::string(rel) + "/" + e.name;
    uint8_t sec = section;
    if (depth == 0) {
      if (!strcasecmp(("/" + e.name).c_str(), SYS_DIR)) continue;
      sec = sectionOf(e.name.c_str());
    }
    walk(fp.c_str(), dirId, sec, depth + 1, progress);
  }
}

void Library::addFile(const char* rel, uint32_t size, uint32_t mtime, uint32_t dirId, uint8_t section) {
  Track t{};
  t.path = addStr(rel);
  t.size = size;
  t.mtime = mtime;
  t.dir = dirId;
  t.section = section;

  // Im alten Index nachsehen: unveraendert -> Tags nicht neu lesen
  uint32_t h = hashLower(rel, strlen(rel));
  const OldEntry* old = nullptr;
  auto it = std::lower_bound(oldEntries.begin(), oldEntries.end(), h, [](const OldEntry& e, uint32_t v) { return e.hash < v; });
  for (; it != oldEntries.end() && it->hash == h; ++it) {
    if (!strcmp(it->path, rel)) { old = &*it; break; }
  }
  bool needTags = true;
  if (old && old->size == size && old->mtime == mtime) {
    t.title = addStr(old->title); t.artist = addStr(old->artist);
    t.album = addStr(old->album); t.albumArtist = addStr(old->aa);
    t.trackNo = old->track; t.discNo = old->disc;
    t.embCover = old->emb;
    needTags = t.embCover && !thumbExists(t.embCover);   // Coverbild fehlt -> neu erzeugen
    reused++;
  }
  if (needTags) {
    String full = sdPath(rel);
    TagInfo tags;
    readTags(full.c_str(), tags);
    if (!old || old->size != size || old->mtime != mtime) {
      parsed++;
      if (tags.title.empty()) {
        // Kein Titel-Tag: Dateiname ohne Endung
        const char* name = strrchr(rel, '/');
        name = name ? name + 1 : rel;
        const char* dot = strrchr(name, '.');
        t.title = addStr(name, dot ? (size_t)(dot - name) : strlen(name));
      } else t.title = addStr(tags.title.c_str());
      t.artist = addStr(tags.artist.c_str());
      t.album = addStr(tags.album.c_str());
      t.albumArtist = addStr(tags.albumArtist.c_str());
      t.trackNo = tags.track;
      t.discNo = tags.disc;
      t.embCover = coverKey(full.c_str(), tags);
    }
    if (t.embCover && !thumbExists(t.embCover)) {
      uint32_t len = 0;
      uint8_t* data = loadCoverBytes(full.c_str(), tags, &len, MAX_COVER_BYTES);
      writeThumb(t.embCover, data, len);
      if (data) tagFree(data);
    }
  }
  t.cover = t.embCover;
  if (!t.cover) {
    Dir& d = dirs[dirId];
    if (d.coverKey && !thumbExists(d.coverKey)) {
      uint32_t len = 0;
      uint8_t* data = readWholeFile(sdPath(str(d.coverPath)).c_str(), &len, MAX_COVER_BYTES);
      writeThumb(d.coverKey, data, len);
      if (data) tagFree(data);
    }
    t.cover = d.coverKey;
  }
  tracks.push_back(t);
}

void Library::scan(std::function<void(int, const char*)> progress) {
  pool.clear();
  tracks.clear(); dirs.clear(); groups.clear(); artists.clear(); playlists.clear();
  albumGroups.clear(); bookGroups.clear(); podcastGroups.clear(); favorites.clear(); allTitles.clear();
  pool.reserve(256 * 1024);
  pool.push_back('\0');   // Offset 0 = leerer Text
  reused = parsed = scanned = 0;
  if (!isMounted) return;

  // Vorhandene Coverbilder auflisten
  thumbSet.clear();
  for (int i = 0; i < 16; i++) {
    char p[40];
    snprintf(p, sizeof(p), "%s" SYS_DIR "/thumbs/%X", drv, i);
    FF_DIR d;
    FILINFO fi;
    if (f_opendir(&d, p) != FR_OK) continue;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) thumbSet.insert(strtoul(fi.fname, nullptr, 16));
    f_closedir(&d);
  }

  loadIndex();
  walk("", -1, SEC_SONSTIGE, 0, progress);
  if (parsed > 0 || reused != (int)oldEntries.size()) saveIndex();
  oldEntries.clear();
  oldEntries.shrink_to_fit();
  if (oldBuf) { tagFree(oldBuf); oldBuf = nullptr; }
  Serial.printf("Bibliothek: %u Titel (%d neu gelesen), %u Ordner\n", (unsigned)tracks.size(), parsed, (unsigned)dirs.size());
  buildViews();
}

// ---------- Ansichten aufbauen (Alben, Kuenstler, ...) ----------
static bool isVarious(const char* s) {
  return eqFold(s, "Various Artists") || eqFold(s, "Various") || eqFold(s, "VA") ||
         eqFold(s, "Verschiedene Interpreten") || eqFold(s, "Verschiedene");
}

void Library::buildViews() {
  const char* fileName = nullptr;
  auto nameOf = [&](uint32_t off) {
    const char* p = str(off);
    const char* s = strrchr(p, '/');
    return s ? s + 1 : p;
  };
  (void)fileName;

  // Gruppen = Ordner mit Titeln
  std::vector<int32_t> dirGroup(dirs.size(), -1);
  for (uint32_t i = 0; i < tracks.size(); i++) {
    uint32_t d = tracks[i].dir;
    if (dirGroup[d] < 0) {
      dirGroup[d] = groups.size();
      Group g;
      g.dir = d;
      g.section = dirs[d].section;
      g.label = g.sub = g.cover = 0;
      groups.push_back(g);
    }
    groups[dirGroup[d]].tracks.push_back(i);
  }

  auto trackLess = [this](uint32_t a, uint32_t b) {
    const Track& x = tracks[a];
    const Track& y = tracks[b];
    if (x.discNo != y.discNo) return x.discNo < y.discNo;
    if (x.trackNo != y.trackNo) return x.trackNo < y.trackNo;
    return cmpFold(str(x.path), str(y.path)) < 0;
  };
  auto titleLess = [this](uint32_t a, uint32_t b) {
    int c = cmpFold(str(tracks[a].title), str(tracks[b].title));
    if (c) return c < 0;
    return cmpFold(str(tracks[a].artist), str(tracks[b].artist)) < 0;
  };

  uint32_t singles = addStr("Einzelne Titel");
  for (uint32_t gi = 0; gi < groups.size(); gi++) {
    Group& g = groups[gi];
    std::sort(g.tracks.begin(), g.tracks.end(), trackLess);
    const Dir& d = dirs[g.dir];
    const Track& first = tracks[g.tracks[0]];
    bool music = g.section == SEC_ALBEN || g.section == SEC_KUENSTLER || g.section == SEC_SONSTIGE;
    if (d.depth == 0 || (d.depth == 1 && g.section != SEC_SONSTIGE)) g.label = singles;
    else if (music && first.album) g.label = first.album;
    else g.label = d.path + (nameOf(d.path) - str(d.path));
    g.sub = first.albumArtist ? first.albumArtist : first.artist;
    if (g.section == SEC_KUENSTLER && d.depth >= 2) {
      // Interpret = Ordnername direkt unter /Kuenstler
      std::string p = str(d.path);
      size_t a = p.find('/', 1);
      size_t b = p.find('/', a + 1);
      g.sub = addStr(p.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1).c_str());
    }
    for (uint32_t t : g.tracks) if (tracks[t].cover) { g.cover = tracks[t].cover; break; }

    if (music) albumGroups.push_back(gi);
    else if (g.section == SEC_HOERBUECHER) bookGroups.push_back(gi);
    else if (g.section == SEC_PODCASTS) podcastGroups.push_back(gi);
    else if (g.section == SEC_PLAYLISTEN) playlists.push_back({g.label, 0, (int32_t)gi});
  }
  auto groupLess = [this](uint32_t a, uint32_t b) {
    int c = cmpFold(str(groups[a].label), str(groups[b].label));
    if (c) return c < 0;
    return cmpFold(str(groups[a].sub), str(groups[b].sub)) < 0;
  };
  std::sort(albumGroups.begin(), albumGroups.end(), groupLess);
  std::sort(bookGroups.begin(), bookGroups.end(), groupLess);
  std::sort(podcastGroups.begin(), podcastGroups.end(), groupLess);
  std::sort(playlists.begin(), playlists.end(), [this](const Playlist& a, const Playlist& b) { return cmpFold(str(a.name), str(b.name)) < 0; });

  // Kuenstler: Ordner unter /Kuenstler und Interpreten-Tags aller Musiktitel
  std::map<std::string, uint32_t> artistMap;   // gefalteter Name -> Index
  for (uint32_t i = 0; i < tracks.size(); i++) {
    const Track& t = tracks[i];
    if (t.section == SEC_HOERBUECHER || t.section == SEC_PODCASTS) continue;
    uint32_t nameOff = 0;
    int32_t g = dirGroup[t.dir];
    if (t.section == SEC_KUENSTLER && dirs[t.dir].depth >= 2) nameOff = groups[g].sub;
    else if (t.albumArtist && !isVarious(str(t.albumArtist))) nameOff = t.albumArtist;
    else nameOff = t.artist;
    if (!nameOff) continue;
    std::string key;
    const char* p = str(nameOff);
    while (uint32_t c = foldNext(p)) key += (char)(c < 256 ? c : '?');
    auto it = artistMap.find(key);
    uint32_t ai;
    if (it == artistMap.end()) {
      ai = artists.size();
      artistMap[key] = ai;
      artists.push_back(Artist{nameOff, {}, {}});
    } else ai = it->second;
    Artist& a = artists[ai];
    a.tracks.push_back(i);
    if (std::find(a.groups.begin(), a.groups.end(), (uint32_t)g) == a.groups.end()) a.groups.push_back(g);
  }
  for (Artist& a : artists) {
    std::sort(a.groups.begin(), a.groups.end(), groupLess);
    std::sort(a.tracks.begin(), a.tracks.end(), [&](uint32_t x, uint32_t y) {
      int c = cmpFold(str(tracks[x].album), str(tracks[y].album));
      return c ? c < 0 : trackLess(x, y);
    });
  }
  std::sort(artists.begin(), artists.end(), [this](const Artist& a, const Artist& b) { return cmpFold(str(a.name), str(b.name)) < 0; });

  // Favoriten und "Alle Titel"
  for (uint32_t i = 0; i < tracks.size(); i++) {
    uint8_t s = tracks[i].section;
    if (s == SEC_FAVORITEN) favorites.push_back(i);
    if (s != SEC_HOERBUECHER && s != SEC_PODCASTS) allTitles.push_back(i);
  }
  std::sort(favorites.begin(), favorites.end(), titleLess);
  std::sort(allTitles.begin(), allTitles.end(), titleLess);
  // Gleiche Datei in mehreren Ordnern (z.B. Album und Favoriten) nur einmal zeigen
  std::vector<uint32_t> uniq;
  for (uint32_t t : allTitles) {
    if (!uniq.empty()) {
      const Track& a = tracks[uniq.back()];
      const Track& b = tracks[t];
      if (a.size == b.size && !cmpFold(str(a.title), str(b.title)) && !cmpFold(str(a.artist), str(b.artist))) continue;
    }
    uniq.push_back(t);
  }
  allTitles.swap(uniq);

  // Suchindex fuer Playlisten
  pathIndex.clear(); nameIndex.clear(); tailIndex.clear();
  for (uint32_t i = 0; i < tracks.size(); i++) {
    const char* p = str(tracks[i].path);
    const char* n = strrchr(p, '/');
    n = n ? n + 1 : p;
    const char* tail = n;
    if (n - 1 > p) {
      tail = n - 1;
      while (tail > p && tail[-1] != '/') tail--;
    }
    pathIndex.push_back((uint64_t)hashLower(p, strlen(p)) << 32 | i);
    nameIndex.push_back((uint64_t)hashLower(n, strlen(n)) << 32 | i);
    tailIndex.push_back((uint64_t)hashLower(tail, strlen(tail)) << 32 | i);
  }
  std::sort(pathIndex.begin(), pathIndex.end());
  std::sort(nameIndex.begin(), nameIndex.end());
  std::sort(tailIndex.begin(), tailIndex.end());
}

static int lookup(const std::vector<uint64_t>& idx, const char* s) {
  uint64_t h = (uint64_t)hashLower(s, strlen(s)) << 32;
  auto it = std::lower_bound(idx.begin(), idx.end(), h);
  if (it != idx.end() && (*it >> 32) == (h >> 32)) return (int)(*it & 0xFFFFFFFF);
  return -1;
}

int Library::findTrack(const char* path) {
  int i = lookup(pathIndex, path);
  if (i >= 0 && strcasecmp(str(tracks[i].path), path) == 0) return i;
  return -1;
}

// ---------- Playlisten (.m3u / .m3u8) ----------
static bool validUtf8(const char* s) {
  const uint8_t* p = (const uint8_t*)s;
  while (*p) {
    if (*p < 0x80) { p++; continue; }
    int n = (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : (*p & 0xF8) == 0xF0 ? 3 : -1;
    if (n < 0) return false;
    p++;
    for (int i = 0; i < n; i++, p++) if ((*p & 0xC0) != 0x80) return false;
  }
  return true;
}

static std::string normalizePath(const std::string& in) {
  // "/a/b/../c/./d" -> "/a/c/d"
  std::vector<std::string> parts;
  size_t i = 0;
  while (i <= in.size()) {
    size_t j = in.find('/', i);
    if (j == std::string::npos) j = in.size();
    std::string p = in.substr(i, j - i);
    if (p == "..") { if (!parts.empty()) parts.pop_back(); }
    else if (!p.empty() && p != ".") parts.push_back(p);
    i = j + 1;
  }
  std::string out;
  for (auto& p : parts) { out += '/'; out += p; }
  return out;
}

std::vector<uint32_t> Library::playlistTracks(int idx) {
  std::vector<uint32_t> out;
  if (idx < 0 || idx >= (int)playlists.size()) return out;
  const Playlist& pl = playlists[idx];
  if (pl.group >= 0) return groups[pl.group].tracks;

  uint32_t len;
  char* buf = (char*)readWholeFile(sdPath(str(pl.path)).c_str(), &len, 4u << 20);
  if (!buf) return out;
  std::string dir = str(pl.path);
  dir = dir.substr(0, dir.rfind('/'));
  bool utf8 = validUtf8(buf);
  char* p = buf;
  if ((uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB && (uint8_t)p[2] == 0xBF) p += 3;
  while (*p) {
    char* e = p;
    while (*e && *e != '\n' && *e != '\r') e++;
    std::string line(p, e - p);
    p = *e ? e + 1 : e;
    size_t a = line.find_first_not_of(" \t");
    if (a == std::string::npos || line[a] == '#') continue;
    line = line.substr(a);
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
    if (!utf8) {
      std::string u;
      for (unsigned char c : line) {
        if (c < 0x80) u += (char)c;
        else { u += (char)(0xC0 | (c >> 6)); u += (char)(0x80 | (c & 0x3F)); }
      }
      line = u;
    }
    if (!strncasecmp(line.c_str(), "file://", 7)) {
      // URL-Schreibweise: %20 usw. dekodieren
      std::string u;
      for (size_t i = 7; i < line.size(); i++) {
        if (line[i] == '%' && i + 2 < line.size()) { u += (char)strtol(line.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else u += line[i];
      }
      line = u;
    }
    for (auto& c : line) if (c == '\\') c = '/';
    bool absolute = line[0] == '/' || (line.size() > 1 && line[1] == ':');
    int found = -1;
    if (!absolute) found = findTrack(normalizePath(dir + "/" + line).c_str());
    else if (line[1] != ':') found = findTrack(normalizePath(line).c_str());
    if (found < 0) {
      // Pfad vom PC (z.B. D:/Musik/...): ueber "Ordner/Datei" bzw. Dateinamen suchen
      std::string n = line.substr(line.rfind('/') + 1);
      size_t s2 = line.rfind('/', line.rfind('/') - 1);
      std::string tail = s2 == std::string::npos ? n : line.substr(s2 + 1);
      found = lookup(tailIndex, tail.c_str());
      if (found < 0) found = lookup(nameIndex, n.c_str());
    }
    if (found >= 0) out.push_back(found);
  }
  tagFree(buf);
  return out;
}
