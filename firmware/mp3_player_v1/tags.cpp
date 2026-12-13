// ===== Tags aus Audiodateien lesen =====
#include "tags.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#if defined(ARDUINO)
#include <esp_heap_caps.h>
void* tagAlloc(size_t n) {
  void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : malloc(n);
}
void* tagRealloc(void* p, size_t n) {
  void* q = heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return q ? q : realloc(p, n);
}
#else
void* tagAlloc(size_t n) { return malloc(n); }
void* tagRealloc(void* p, size_t n) { return realloc(p, n); }
#endif
void tagFree(void* p) { free(p); }

static const uint32_t MAX_TEXT  = 1024;              // laengster Tag-Text, der gelesen wird
static const uint32_t MAX_OGG_COMMENT = 8u << 20;    // Ogg-Kommentarblock inkl. Cover (Base64)
static const uint32_t MAX_FLAC_COMMENT = 256u << 10;

TagInfo::~TagInfo() { clearCover(); }
void TagInfo::clearCover() {
  if (coverMem) tagFree(coverMem);
  coverMem = nullptr;
  coverMemLen = 0;
  coverKind = COVER_NONE;
  coverOff = coverLen = 0;
  coverUnsync = false;
}

uint32_t fnv1a(const void* data, size_t n, uint32_t h) {
  const uint8_t* p = (const uint8_t*)data;
  for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

// ---------- kleine Lesehelfer ----------
static uint32_t be32(const uint8_t* b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static uint32_t le32(const uint8_t* b) { return (uint32_t)b[3] << 24 | (uint32_t)b[2] << 16 | (uint32_t)b[1] << 8 | b[0]; }
static uint32_t syncsafe(const uint8_t* b) {
  return (uint32_t)(b[0] & 0x7f) << 21 | (uint32_t)(b[1] & 0x7f) << 14 | (uint32_t)(b[2] & 0x7f) << 7 | (b[3] & 0x7f);
}

static bool readAt(FILE* f, uint32_t pos, void* buf, size_t n) {
  if (fseek(f, pos, SEEK_SET) != 0) return false;
  return fread(buf, 1, n, f) == n;
}

static uint32_t fileSize(FILE* f) {
  fseek(f, 0, SEEK_END);
  long s = ftell(f);
  return s < 0 ? 0 : (uint32_t)s;
}

static void appendUtf8(std::string& s, uint32_t cp) {
  if (cp < 0x80) s += (char)cp;
  else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
  else if (cp < 0x10000) { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
  else { s += (char)(0xF0 | (cp >> 18)); s += (char)(0x80 | ((cp >> 12) & 0x3F)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
}

static std::string latin1ToUtf8(const uint8_t* p, size_t n) {
  std::string s;
  for (size_t i = 0; i < n && p[i]; i++) appendUtf8(s, p[i]);
  return s;
}

static std::string cleanText(std::string s) {
  // Steuerzeichen (Tabs, Zeilenumbrueche) durch Leerzeichen ersetzen, Raender kuerzen
  for (auto& c : s) if ((uint8_t)c < 0x20) c = ' ';
  size_t a = s.find_first_not_of(' ');
  if (a == std::string::npos) return std::string();
  size_t b = s.find_last_not_of(' ');
  return s.substr(a, b - a + 1);
}

// Text in ID3-Kodierung (0 Latin-1, 1 UTF-16 mit BOM, 2 UTF-16BE, 3 UTF-8) -> UTF-8.
// *used = verbrauchte Bytes inkl. Nullterminator.
static std::string id3Text(uint8_t enc, const uint8_t* p, size_t n, size_t* used = nullptr) {
  std::string s;
  size_t i = 0;
  if (enc == 1 || enc == 2) {
    bool le = false;
    if (enc == 1 && n >= 2) {
      if (p[0] == 0xFF && p[1] == 0xFE) { le = true; i = 2; }
      else if (p[0] == 0xFE && p[1] == 0xFF) { le = false; i = 2; }
    }
    while (i + 1 < n) {
      uint32_t c = le ? (p[i] | p[i + 1] << 8) : (p[i] << 8 | p[i + 1]);
      i += 2;
      if (c == 0) break;
      if (c >= 0xD800 && c < 0xDC00 && i + 1 < n) {
        uint32_t c2 = le ? (p[i] | p[i + 1] << 8) : (p[i] << 8 | p[i + 1]);
        if (c2 >= 0xDC00 && c2 < 0xE000) { i += 2; c = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00); }
      }
      appendUtf8(s, c);
    }
  } else {
    while (i < n) {
      uint8_t c = p[i++];
      if (c == 0) break;
      if (enc == 3) s += (char)c; else appendUtf8(s, c);
    }
  }
  if (used) *used = i;
  return s;
}

static uint16_t parseNum(const std::string& s) {
  return (uint16_t)atoi(s.c_str());   // "3/12" -> 3
}

static bool ieq(const char* a, const char* b, size_t n) {
  for (size_t i = 0; i < n; i++) if (tolower((uint8_t)a[i]) != tolower((uint8_t)b[i])) return false;
  return true;
}

// ---------- Base64 ----------
static int b64val(uint8_t c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}
// Dekodiert in-place geeignet (out <= in). Rueckgabe: Anzahl Bytes.
static size_t b64decode(const uint8_t* in, size_t n, uint8_t* out) {
  uint32_t acc = 0; int bits = 0; size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    int v = b64val(in[i]);
    if (v < 0) continue;
    acc = (acc << 6) | v; bits += 6;
    if (bits >= 8) { bits -= 8; out[o++] = (uint8_t)(acc >> bits); }
  }
  return o;
}

// FLAC-Picture-Block (Big Endian) im Speicher: liefert Bildtyp und Lage der Bilddaten
static bool parsePictureBlock(const uint8_t* p, size_t n, uint32_t* picType, size_t* dataOff, size_t* dataLen) {
  if (n < 32) return false;
  size_t i = 0;
  *picType = be32(p); i += 4;
  uint32_t ml = be32(p + i); i += 4; if (i + ml > n) return false; i += ml;
  if (i + 4 > n) return false;
  uint32_t dl = be32(p + i); i += 4; if (i + dl > n) return false; i += dl;
  if (i + 20 > n) return false;
  i += 16;
  uint32_t len = be32(p + i); i += 4;
  if (i + len > n || len == 0) return false;
  *dataOff = i; *dataLen = len;
  return true;
}

// ---------- Vorbis-Kommentare (FLAC, Ogg Vorbis, Opus) ----------
static void parseVorbisComments(uint8_t* p, size_t n, TagInfo& t, bool allowPicture) {
  if (n < 8) return;
  size_t i = 0;
  uint32_t vl = le32(p); i = 4 + (size_t)vl;
  if (i + 4 > n) return;
  uint32_t count = le32(p + i); i += 4;
  int bestType = -1;
  for (uint32_t k = 0; k < count && i + 4 <= n; k++) {
    uint32_t len = le32(p + i); i += 4;
    if (len > n - i) break;
    char* e = (char*)(p + i);
    char* eq = (char*)memchr(e, '=', len);
    if (eq) {
      size_t kl = eq - e;
      const char* v = eq + 1;
      size_t vlen = len - kl - 1;
      auto val = [&]() { return cleanText(std::string(v, vlen < MAX_TEXT ? vlen : MAX_TEXT)); };
      if (kl == 5 && ieq(e, "TITLE", 5)) { if (t.title.empty()) t.title = val(); }
      else if (kl == 6 && ieq(e, "ARTIST", 6)) { if (t.artist.empty()) t.artist = val(); }
      else if (kl == 5 && ieq(e, "ALBUM", 5)) { if (t.album.empty()) t.album = val(); }
      else if ((kl == 11 && ieq(e, "ALBUMARTIST", 11)) || (kl == 12 && ieq(e, "ALBUM ARTIST", 12))) {
        if (t.albumArtist.empty()) t.albumArtist = val();
      }
      else if (kl == 11 && ieq(e, "TRACKNUMBER", 11)) t.track = parseNum(val());
      else if (kl == 10 && ieq(e, "DISCNUMBER", 10)) t.disc = parseNum(val());
      else if (allowPicture && ((kl == 22 && ieq(e, "METADATA_BLOCK_PICTURE", 22)) || (kl == 8 && ieq(e, "COVERART", 8)))) {
        bool isBlock = kl == 22;
        // Base64 an Ort und Stelle dekodieren (Ergebnis ist kuerzer)
        uint8_t* raw = (uint8_t*)v;
        size_t rl = b64decode((const uint8_t*)v, vlen, raw);
        uint32_t ptype = 3; size_t off = 0, dl = rl;
        if (isBlock && !parsePictureBlock(raw, rl, &ptype, &off, &dl)) { i += len; continue; }
        if (bestType != 3 && (bestType < 0 || ptype == 3)) {
          uint8_t* m = (uint8_t*)tagAlloc(dl);
          if (m) {
            memcpy(m, raw + off, dl);
            t.clearCover();
            t.coverKind = COVER_MEM; t.coverMem = m; t.coverMemLen = dl;
            bestType = (int)ptype;
          }
        }
      }
    }
    i += len;
  }
}

// ---------- ID3v1 ----------
static void parseId3v1(FILE* f, uint32_t size, TagInfo& t) {
  if (size < 128) return;
  uint8_t b[128];
  if (!readAt(f, size - 128, b, 128) || memcmp(b, "TAG", 3) != 0) return;
  auto field = [&](int off, int len) { return cleanText(latin1ToUtf8(b + off, len)); };
  if (t.title.empty()) t.title = field(3, 30);
  if (t.artist.empty()) t.artist = field(33, 30);
  if (t.album.empty()) t.album = field(63, 30);
  if (t.track == 0 && b[125] == 0 && b[126] != 0) t.track = b[126];
}

// ---------- ID3v2 ----------
static bool isFrameId(const uint8_t* b, int n) {
  for (int i = 0; i < n; i++) if (!((b[i] >= 'A' && b[i] <= 'Z') || (b[i] >= '0' && b[i] <= '9'))) return false;
  return true;
}

static size_t deUnsync(uint8_t* p, size_t n) {
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    p[o++] = p[i];
    if (p[i] == 0xFF && i + 1 < n && p[i + 1] == 0x00) i++;
  }
  return o;
}

// Liest einen ID3v2-Tag ab 'start'. Rueckgabe: Position hinter dem Tag (oder start, wenn keiner da ist).
static uint32_t parseId3v2(FILE* f, uint32_t start, uint32_t fsize, TagInfo& t) {
  uint8_t h[10];
  if (!readAt(f, start, h, 10) || memcmp(h, "ID3", 3) != 0) return start;
  uint8_t ver = h[3], flags = h[5];
  uint32_t size = syncsafe(h + 6);
  uint32_t limit = start + 10 + size;
  uint32_t end = limit + ((flags & 0x10) ? 10 : 0);
  if (limit > fsize) limit = fsize;
  if (ver < 2 || ver > 4) return end;
  bool unsync = flags & 0x80;
  uint32_t pos = start + 10;
  if (ver >= 3 && (flags & 0x40)) {
    uint8_t e[4];
    if (!readAt(f, pos, e, 4)) return end;
    pos += (ver == 4) ? syncsafe(e) : be32(e) + 4;
  }
  const int hl = (ver == 2) ? 6 : 10;
  const int il = (ver == 2) ? 3 : 4;
  int bestPic = -1;
  uint8_t* buf = (uint8_t*)malloc(MAX_TEXT + 16);
  if (!buf) return end;

  while (pos + hl <= limit) {
    uint8_t fh[10];
    if (!readAt(f, pos, fh, hl)) break;
    if (fh[0] == 0 || !isFrameId(fh, il)) break;   // Fuellbytes oder Muell
    uint32_t fsz; uint16_t ff = 0;
    if (ver == 2) fsz = (uint32_t)fh[3] << 16 | fh[4] << 8 | fh[5];
    else {
      ff = fh[8] << 8 | fh[9];
      fsz = be32(fh + 4);
      if (ver == 4) {
        // v2.4 nutzt "syncsafe"-Groessen, manche Programme (iTunes) schreiben aber normale
        uint32_t ss = syncsafe(fh + 4);
        if (ss != fsz) {
          uint8_t nx[4];
          bool ssOk = pos + hl + ss + 4 > limit || (readAt(f, pos + hl + ss, nx, 4) && (nx[0] == 0 || isFrameId(nx, 4)));
          bool beOk = pos + hl + fsz + 4 <= limit && readAt(f, pos + hl + fsz, nx, 4) && (nx[0] == 0 || isFrameId(nx, 4));
          fsz = (ssOk || !beOk) ? ss : fsz;
        }
      }
    }
    if (fsz == 0 || pos + hl + fsz > limit) break;
    uint32_t dpos = pos + hl, dlen = fsz;
    bool fUnsync = unsync, skip = false;
    if (ver == 3) {
      if (ff & 0x00C0) skip = true;               // komprimiert/verschluesselt
      if (ff & 0x0020) { dpos++; dlen--; }        // Gruppen-Byte
    } else if (ver == 4) {
      if (ff & 0x000C) skip = true;
      if (ff & 0x0040) { dpos++; dlen--; }
      if (ff & 0x0002) fUnsync = true;
      if (ff & 0x0001) { dpos += 4; dlen -= 4; }
    }
    char id[5] = {0};
    memcpy(id, fh, il);

    std::string* target = nullptr;
    int numField = 0;
    if (!strcmp(id, "TIT2") || !strcmp(id, "TT2")) target = &t.title;
    else if (!strcmp(id, "TPE1") || !strcmp(id, "TP1")) target = &t.artist;
    else if (!strcmp(id, "TPE2") || !strcmp(id, "TP2")) target = &t.albumArtist;
    else if (!strcmp(id, "TALB") || !strcmp(id, "TAL")) target = &t.album;
    else if (!strcmp(id, "TRCK") || !strcmp(id, "TRK")) numField = 1;
    else if (!strcmp(id, "TPOS") || !strcmp(id, "TPA")) numField = 2;

    if (!skip && (target || numField) && dlen >= 1) {
      uint32_t n = dlen < MAX_TEXT ? dlen : MAX_TEXT;
      if (readAt(f, dpos, buf, n)) {
        if (fUnsync) n = deUnsync(buf, n);
        std::string s = cleanText(id3Text(buf[0], buf + 1, n - 1));
        if (target) { if (target->empty()) *target = s; }
        else if (numField == 1) t.track = parseNum(s);
        else t.disc = parseNum(s);
      }
    } else if (!skip && (!strcmp(id, "APIC") || !strcmp(id, "PIC")) && dlen > 8) {
      uint32_t n = dlen < 600 ? dlen : 600;
      if (readAt(f, dpos, buf, n)) {
        uint8_t enc = buf[0];
        size_t i = 1;
        if (ver == 2) i += 3;                                   // Bildformat "JPG"/"PNG"
        else { while (i < n && buf[i]) i++; i++; }               // MIME-Typ
        if (i < n) {
          uint8_t ptype = buf[i++];
          size_t used = 0;
          id3Text(enc, buf + i, n - i, &used);                  // Beschreibung ueberspringen
          i += used;
          if (i < dlen && (bestPic < 0 || (ptype == 3 && bestPic != 3))) {
            t.clearCover();
            t.coverKind = COVER_FILE;
            t.coverOff = dpos + i;
            t.coverLen = dlen - i;
            t.coverUnsync = fUnsync;
            bestPic = ptype;
          }
        }
      }
    }
    pos += hl + fsz;
  }
  free(buf);
  return end;
}

// ---------- MP4 / M4A ----------
static void mp4Data(FILE* f, uint32_t pos, uint32_t end, TagInfo& t, const uint8_t* type) {
  // Sucht das 'data'-Atom im Eintrag
  uint8_t h[16];
  while (pos + 16 <= end) {
    if (!readAt(f, pos, h, 16)) return;
    uint32_t sz = be32(h);
    if (sz < 8 || pos + sz > end) return;
    if (!memcmp(h + 4, "data", 4)) {
      uint32_t dpos = pos + 16, dlen = sz - 16;
      if (!memcmp(type, "covr", 4)) {
        if (t.coverKind == COVER_NONE && dlen > 0) {
          t.coverKind = COVER_FILE; t.coverOff = dpos; t.coverLen = dlen;
        }
      } else if (!memcmp(type, "trkn", 4) || !memcmp(type, "disk", 4)) {
        uint8_t d[4];
        if (dlen >= 4 && readAt(f, dpos, d, 4)) {
          uint16_t v = d[2] << 8 | d[3];
          if (type[0] == 't') t.track = v; else t.disc = v;
        }
      } else {
        std::string* target = nullptr;
        if (!memcmp(type, "\xA9nam", 4)) target = &t.title;
        else if (!memcmp(type, "\xA9" "ART", 4)) target = &t.artist;
        else if (!memcmp(type, "aART", 4)) target = &t.albumArtist;
        else if (!memcmp(type, "\xA9" "alb", 4)) target = &t.album;
        if (target && target->empty()) {
          uint32_t n = dlen < MAX_TEXT ? dlen : MAX_TEXT;
          std::string s(n, '\0');
          if (n && readAt(f, dpos, &s[0], n)) *target = cleanText(s.c_str());
        }
      }
      return;
    }
    pos += sz;
  }
}

static void mp4Walk(FILE* f, uint32_t pos, uint32_t end, int depth, TagInfo& t) {
  uint8_t h[16];
  while (pos + 8 <= end && depth < 8) {
    if (!readAt(f, pos, h, 8)) return;
    uint64_t sz = be32(h);
    uint32_t hdr = 8;
    if (sz == 1) {
      if (!readAt(f, pos + 8, h + 8, 8)) return;
      sz = ((uint64_t)be32(h + 8) << 32) | be32(h + 12);
      hdr = 16;
    } else if (sz == 0) sz = end - pos;
    if (sz < hdr || pos + sz > end) return;
    const uint8_t* type = h + 4;
    uint32_t inner = pos + hdr, iend = (uint32_t)(pos + sz);
    if (!memcmp(type, "moov", 4) || !memcmp(type, "udta", 4) || !memcmp(type, "ilst", 4)) {
      if (!memcmp(type, "ilst", 4)) {
        // Jeder Eintrag in ilst ist ein Tag (©nam, covr, ...)
        uint32_t p = inner;
        uint8_t eh[8];
        while (p + 8 <= iend) {
          if (!readAt(f, p, eh, 8)) break;
          uint32_t es = be32(eh);
          if (es < 8 || p + es > iend) break;
          mp4Data(f, p + 8, p + es, t, eh + 4);
          p += es;
        }
      } else mp4Walk(f, inner, iend, depth + 1, t);
    } else if (!memcmp(type, "meta", 4)) {
      uint8_t m[8];
      if (readAt(f, inner, m, 8)) {
        // "meta" ist meist ein Full-Atom (4 Bytes Version/Flags), bei QuickTime nicht
        uint32_t child = memcmp(m + 4, "hdlr", 4) == 0 ? inner : inner + 4;
        mp4Walk(f, child, iend, depth + 1, t);
      }
    }
    pos = iend;
  }
}

// ---------- FLAC ----------
static void parseFlac(FILE* f, uint32_t pos, uint32_t fsize, TagInfo& t) {
  uint8_t h[4];
  if (!readAt(f, pos, h, 4) || memcmp(h, "fLaC", 4)) return;
  pos += 4;
  int bestPic = -1;
  for (int k = 0; k < 64 && pos + 4 <= fsize; k++) {
    if (!readAt(f, pos, h, 4)) return;
    bool last = h[0] & 0x80;
    uint8_t type = h[0] & 0x7F;
    uint32_t len = (uint32_t)h[1] << 16 | h[2] << 8 | h[3];
    uint32_t d = pos + 4;
    if (type == 4 && len <= MAX_FLAC_COMMENT) {
      uint8_t* b = (uint8_t*)tagAlloc(len + 1);
      if (b && readAt(f, d, b, len)) parseVorbisComments(b, len, t, false);
      if (b) tagFree(b);
    } else if (type == 6 && len > 32) {
      uint32_t n = len < 1024 ? len : 1024;
      uint8_t* b = (uint8_t*)malloc(n);
      if (b && readAt(f, d, b, n)) {
        uint32_t ptype = be32(b);
        size_t i = 4;
        uint32_t ml = be32(b + i); i += 4 + ml;
        if (i + 4 <= n) {
          uint32_t dl = be32(b + i); i += 4 + dl;
          if (i + 20 <= n) {
            i += 16;
            uint32_t plen = be32(b + i); i += 4;
            if (plen > 0 && i + plen <= len && (bestPic < 0 || (ptype == 3 && bestPic != 3))) {
              t.clearCover();
              t.coverKind = COVER_FILE; t.coverOff = d + i; t.coverLen = plen;
              bestPic = ptype;
            }
          }
        }
      }
      free(b);
    }
    pos = d + len;
    if (last) break;
  }
}

// ---------- Ogg (Vorbis, Opus) ----------
static void parseOgg(FILE* f, uint32_t fsize, TagInfo& t) {
  uint8_t h[27], seg[255];
  uint32_t pos = 0, serial = 0;
  int packet = 0;
  uint8_t* buf = nullptr;
  uint32_t blen = 0, bcap = 0;
  bool done = false, truncated = false;
  for (int page = 0; page < 5000 && !done && pos + 27 <= fsize; page++) {
    if (!readAt(f, pos, h, 27) || memcmp(h, "OggS", 4)) break;
    uint32_t ser = le32(h + 14);
    if (page == 0) serial = ser;
    uint8_t ns = h[26];
    if (!readAt(f, pos + 27, seg, ns)) break;
    uint32_t dp = pos + 27 + ns;
    uint32_t total = 0;
    for (int i = 0; i < ns; i++) total += seg[i];
    if (ser == serial) {
      for (int i = 0; i < ns && !done; i++) {
        uint32_t l = seg[i];
        if (packet == 1 && l) {
          if (blen + l > MAX_OGG_COMMENT) truncated = true;
          else {
            if (blen + l > bcap) {
              bcap = bcap ? bcap * 2 : 65536;
              while (bcap < blen + l) bcap *= 2;
              uint8_t* nb = (uint8_t*)tagRealloc(buf, bcap);
              if (!nb) { truncated = true; done = true; break; }
              buf = nb;
            }
            if (!readAt(f, dp, buf + blen, l)) { done = true; break; }
            blen += l;
          }
        }
        dp += l;
        if (l < 255) { if (packet == 1) done = true; packet++; }
      }
    }
    pos = pos + 27 + ns + total;
  }
  if (buf) {
    size_t skip = 0;
    if (blen >= 7 && buf[0] == 3 && !memcmp(buf + 1, "vorbis", 6)) skip = 7;
    else if (blen >= 8 && !memcmp(buf, "OpusTags", 8)) skip = 8;
    if (skip) parseVorbisComments(buf + skip, blen - skip, t, !truncated);
    tagFree(buf);
  }
}

// ---------- WAV ----------
static void parseWav(FILE* f, uint32_t fsize, TagInfo& t) {
  uint8_t h[12];
  if (!readAt(f, 0, h, 12) || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return;
  uint32_t pos = 12;
  uint8_t c[8];
  while (pos + 8 <= fsize) {
    if (!readAt(f, pos, c, 8)) break;
    uint32_t sz = le32(c + 4);
    uint32_t d = pos + 8;
    if (!memcmp(c, "LIST", 4) && sz >= 4) {
      uint8_t lt[4];
      if (readAt(f, d, lt, 4) && !memcmp(lt, "INFO", 4)) {
        uint32_t p = d + 4, e = d + sz;
        uint8_t sc[8];
        while (p + 8 <= e && readAt(f, p, sc, 8)) {
          uint32_t ss = le32(sc + 4);
          std::string* target = nullptr;
          int num = 0;
          if (!memcmp(sc, "INAM", 4)) target = &t.title;
          else if (!memcmp(sc, "IART", 4)) target = &t.artist;
          else if (!memcmp(sc, "IPRD", 4)) target = &t.album;
          else if (!memcmp(sc, "ITRK", 4) || !memcmp(sc, "IPRT", 4)) num = 1;
          if ((target || num) && ss > 0) {
            uint32_t n = ss < MAX_TEXT ? ss : MAX_TEXT;
            std::string s(n, '\0');
            if (readAt(f, p + 8, &s[0], n)) {
              s = cleanText(s.c_str());
              if (target && target->empty()) *target = s;
              else if (num) t.track = parseNum(s);
            }
          }
          p += 8 + ss + (ss & 1);
        }
      }
    } else if (!memcmp(c, "id3 ", 4) || !memcmp(c, "ID3 ", 4)) {
      parseId3v2(f, d, fsize, t);
    }
    pos = d + sz + (sz & 1);
  }
}

static const char* extOf(const char* path) {
  const char* dot = strrchr(path, '.');
  const char* slash = strrchr(path, '/');
  return (dot && (!slash || dot > slash)) ? dot + 1 : "";
}

static bool extIs(const char* ext, const char* e) {
  size_t n = strlen(e);
  return strlen(ext) == n && ieq(ext, e, n);
}

bool readTags(const char* fullPath, TagInfo& t) {
  FILE* f = fopen(fullPath, "rb");
  if (!f) return false;
  uint32_t fsize = fileSize(f);
  const char* ext = extOf(fullPath);

  if (extIs(ext, "m4a") || extIs(ext, "m4b") || extIs(ext, "mp4")) {
    mp4Walk(f, 0, fsize, 0, t);
  } else if (extIs(ext, "flac")) {
    uint32_t p = parseId3v2(f, 0, fsize, t);   // manche FLACs haben (falsch) einen ID3-Tag davor
    parseFlac(f, p, fsize, t);
  } else if (extIs(ext, "ogg") || extIs(ext, "oga") || extIs(ext, "opus")) {
    parseOgg(f, fsize, t);
  } else if (extIs(ext, "wav")) {
    parseWav(f, fsize, t);
  } else {
    // MP3, AAC (ADTS): ID3v2 am Anfang (evtl. mehrere), ID3v1 am Ende
    uint32_t p = 0;
    for (int i = 0; i < 3; i++) {
      uint32_t n = parseId3v2(f, p, fsize, t);
      if (n == p) break;
      p = n;
    }
    parseId3v1(f, fsize, t);
  }
  fclose(f);
  return true;
}

uint8_t* loadCoverBytes(const char* fullPath, const TagInfo& t, uint32_t* len, uint32_t maxLen) {
  *len = 0;
  if (t.coverKind == COVER_MEM) {
    if (!t.coverMem || t.coverMemLen > maxLen) return nullptr;
    uint8_t* b = (uint8_t*)tagAlloc(t.coverMemLen);
    if (!b) return nullptr;
    memcpy(b, t.coverMem, t.coverMemLen);
    *len = t.coverMemLen;
    return b;
  }
  if (t.coverKind != COVER_FILE || t.coverLen == 0 || t.coverLen > maxLen) return nullptr;
  FILE* f = fopen(fullPath, "rb");
  if (!f) return nullptr;
  uint8_t* b = (uint8_t*)tagAlloc(t.coverLen);
  if (b && !readAt(f, t.coverOff, b, t.coverLen)) { tagFree(b); b = nullptr; }
  fclose(f);
  if (!b) return nullptr;
  *len = t.coverUnsync ? (uint32_t)deUnsync(b, t.coverLen) : t.coverLen;
  return b;
}

uint32_t coverKey(const char* fullPath, const TagInfo& t) {
  // Laenge + die ersten 4 KB des Bildes: gleiche Albumcover in vielen Dateien ergeben denselben Schluessel
  uint32_t h = 2166136261u;
  if (t.coverKind == COVER_MEM) {
    h = fnv1a(&t.coverMemLen, 4, h);
    h = fnv1a(t.coverMem, t.coverMemLen < 4096 ? t.coverMemLen : 4096, h);
  } else if (t.coverKind == COVER_FILE) {
    FILE* f = fopen(fullPath, "rb");
    if (!f) return 0;
    uint8_t b[1024];
    uint32_t n = t.coverLen < 4096 ? t.coverLen : 4096;
    h = fnv1a(&t.coverLen, 4, h);
    fseek(f, t.coverOff, SEEK_SET);
    while (n) {
      uint32_t r = n < sizeof(b) ? n : sizeof(b);
      if (fread(b, 1, r, f) != r) break;
      h = fnv1a(b, r, h);
      n -= r;
    }
    fclose(f);
  } else return 0;
  return h ? h : 1;
}
