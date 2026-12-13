// ===== Coverbilder dekodieren und verkleinern =====
// JPEG ueber die Bibliothek JPEGDEC (bitbank2), PNG mit eigenem kleinem Dekoder,
// damit auch grosse PNGs (ueber 320 px breit) funktionieren.
#include "cover.h"
#include "tags.h"
#include <JPEGDEC.h>
#include <string.h>
#include <stdlib.h>

// ---------- Verkleinern: Pixel in N x N Kaesten mitteln ----------
struct Bins {
  int N = 0, side = 0, x0 = 0, y0 = 0;
  uint32_t* acc = nullptr;   // pro Kasten: r, g, b, Anzahl

  bool init(int n, int w, int h) {
    N = n;
    side = w < h ? w : h;
    x0 = (w - side) / 2;
    y0 = (h - side) / 2;
    acc = (uint32_t*)tagAlloc((size_t)N * N * 4 * sizeof(uint32_t));
    if (acc) memset(acc, 0, (size_t)N * N * 4 * sizeof(uint32_t));
    return acc && side > 0;
  }
  ~Bins() { if (acc) tagFree(acc); }

  inline void add(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    x -= x0; y -= y0;
    if (x < 0 || y < 0 || x >= side || y >= side) return;
    uint32_t* a = acc + ((size_t)(y * N / side) * N + (x * N / side)) * 4;
    a[0] += r; a[1] += g; a[2] += b; a[3]++;
  }

  void finish(uint16_t* out) {
    for (int oy = 0; oy < N; oy++) {
      for (int ox = 0; ox < N; ox++) {
        uint32_t* a = acc + ((size_t)oy * N + ox) * 4;
        if (a[3] == 0) {
          // Bild kleiner als N: naechstgelegenen gefuellten Kasten nehmen
          int sx = ox * side / N, sy = oy * side / N;
          a = acc + ((size_t)(sy * N / side) * N + (sx * N / side)) * 4;
        }
        uint32_t n = a[3] ? a[3] : 1;
        uint32_t r = a[0] / n, g = a[1] / n, b = a[2] / n;
        out[oy * N + ox] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
      }
    }
  }
};

// ---------- JPEG ----------
static Bins* jpgBins = nullptr;
static int jpgW = 0, jpgH = 0;

static int jpegDraw(JPEGDRAW* d) {
  for (int yy = 0; yy < d->iHeight; yy++) {
    int y = d->y + yy;
    if (y >= jpgH) break;
    const uint16_t* row = d->pPixels + yy * d->iWidth;
    for (int xx = 0; xx < d->iWidth; xx++) {
      int x = d->x + xx;
      if (x >= jpgW) break;
      uint16_t p = row[xx];
      uint8_t r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
      jpgBins->add(x, y, (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2));
    }
  }
  return 1;
}

static bool decodeJpeg(uint8_t* data, uint32_t len, uint16_t* out, int N) {
  static JPEGDEC* jpeg = nullptr;
  if (!jpeg) jpeg = new JPEGDEC();
  if (!jpeg || !jpeg->openRAM(data, (int)len, jpegDraw)) return false;
  int w = jpeg->getWidth(), h = jpeg->getHeight();
  int minSide = w < h ? w : h;
  int scale = 1, opt = 0;
  // Groesste Verkleinerung waehlen, die noch mindestens N Pixel uebrig laesst (spart Zeit)
  if (minSide / 8 >= N) { scale = 8; opt = JPEG_SCALE_EIGHTH; }
  else if (minSide / 4 >= N) { scale = 4; opt = JPEG_SCALE_QUARTER; }
  else if (minSide / 2 >= N) { scale = 2; opt = JPEG_SCALE_HALF; }
  if (jpeg->getJPEGType() == JPEG_MODE_PROGRESSIVE) { scale = 8; opt = JPEG_SCALE_EIGHTH; }  // nur Vorschau moeglich
  jpgW = (w + scale - 1) / scale;
  jpgH = (h + scale - 1) / scale;
  Bins bins;
  if (!bins.init(N, jpgW, jpgH)) { jpeg->close(); return false; }
  jpgBins = &bins;
  jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
  int ok = jpeg->decode(0, 0, opt);
  jpeg->close();
  jpgBins = nullptr;
  if (!ok) return false;
  bins.finish(out);
  return true;
}

// ---------- Inflate (zlib/Deflate), kompakt nach dem Vorbild von "puff" ----------
struct RowSink {
  virtual void feed(const uint8_t* d, size_t n) = 0;
};

struct Huff {
  int16_t count[16];
  int16_t symbol[288];
};

struct Inflater {
  const uint8_t* in; size_t len, pos;
  uint32_t bitbuf; int bitcnt;
  uint8_t* win; uint32_t wpos;
  RowSink* sink;
  bool err;

  int bits(int need) {
    uint32_t val = bitbuf;
    while (bitcnt < need) {
      if (pos >= len) { err = true; return 0; }
      val |= (uint32_t)in[pos++] << bitcnt;
      bitcnt += 8;
    }
    bitbuf = val >> need;
    bitcnt -= need;
    return (int)(val & ((1u << need) - 1));
  }
  inline void put(uint8_t b) {
    win[wpos & 0x7FFF] = b;
    wpos++;
    if ((wpos & 0x7FFF) == 0) sink->feed(win, 32768);
  }
  int decode(const Huff& h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l <= 15; l++) {
      code |= bits(1);
      if (err) return -1;
      int count = h.count[l];
      if (code - count < first) return h.symbol[index + (code - first)];
      index += count; first += count;
      first <<= 1; code <<= 1;
    }
    return -1;
  }
};

static int construct(Huff& h, const int16_t* length, int n) {
  for (int l = 0; l < 16; l++) h.count[l] = 0;
  for (int s = 0; s < n; s++) h.count[length[s]]++;
  if (h.count[0] == n) return 0;
  int left = 1;
  for (int l = 1; l < 16; l++) { left <<= 1; left -= h.count[l]; if (left < 0) return left; }
  int16_t offs[16];
  offs[1] = 0;
  for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h.count[l];
  for (int s = 0; s < n; s++) if (length[s]) h.symbol[offs[length[s]]++] = s;
  return left;
}

static const int16_t LBASE[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const int16_t LEXT[29]  = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const int16_t DBASE[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const int16_t DEXT[30]  = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

static bool infCodes(Inflater& s, const Huff& lc, const Huff& dc) {
  for (;;) {
    int sym = s.decode(lc);
    if (sym < 0) return false;
    if (sym < 256) s.put((uint8_t)sym);
    else if (sym == 256) return true;
    else {
      sym -= 257;
      if (sym >= 29) return false;
      int len = LBASE[sym] + s.bits(LEXT[sym]);
      int ds = s.decode(dc);
      if (ds < 0 || ds >= 30) return false;
      uint32_t dist = DBASE[ds] + s.bits(DEXT[ds]);
      if (s.err || dist > s.wpos) return false;
      while (len--) s.put(s.win[(s.wpos - dist) & 0x7FFF]);
    }
  }
}

static bool inflateZlib(const uint8_t* in, size_t len, RowSink* sink) {
  if (len < 2 || (in[0] & 0x0F) != 8 || (in[1] & 0x20)) return false;
  Inflater s{};
  s.in = in; s.len = len; s.pos = 2;
  s.sink = sink;
  s.win = (uint8_t*)tagAlloc(32768);
  Huff* lc = (Huff*)malloc(sizeof(Huff));
  Huff* dc = (Huff*)malloc(sizeof(Huff));
  int16_t* lengths = (int16_t*)malloc(320 * sizeof(int16_t));
  bool ok = s.win && lc && dc && lengths;
  int last = 0;
  while (ok && !last) {
    last = s.bits(1);
    int type = s.bits(2);
    if (s.err) { ok = false; break; }
    if (type == 0) {
      s.bitbuf = 0; s.bitcnt = 0;
      if (s.pos + 4 > s.len) { ok = false; break; }
      unsigned n = s.in[s.pos] | s.in[s.pos + 1] << 8;
      s.pos += 4;
      if (s.pos + n > s.len) { ok = false; break; }
      while (n--) s.put(s.in[s.pos++]);
    } else if (type == 1) {
      int16_t* l = lengths;
      int i = 0;
      for (; i < 144; i++) l[i] = 8;
      for (; i < 256; i++) l[i] = 9;
      for (; i < 280; i++) l[i] = 7;
      for (; i < 288; i++) l[i] = 8;
      construct(*lc, l, 288);
      for (i = 0; i < 30; i++) l[i] = 5;
      construct(*dc, l, 30);
      ok = infCodes(s, *lc, *dc);
    } else if (type == 2) {
      static const uint8_t ORDER[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
      int nlen = s.bits(5) + 257, ndist = s.bits(5) + 1, ncode = s.bits(4) + 4;
      if (nlen > 286 || ndist > 30) { ok = false; break; }
      int i = 0;
      for (; i < ncode; i++) lengths[ORDER[i]] = s.bits(3);
      for (; i < 19; i++) lengths[ORDER[i]] = 0;
      if (construct(*lc, lengths, 19) != 0) { ok = false; break; }
      i = 0;
      while (i < nlen + ndist) {
        int sym = s.decode(*lc);
        if (sym < 0) { ok = false; break; }
        if (sym < 16) lengths[i++] = sym;
        else {
          int len = 0, rep;
          if (sym == 16) { if (i == 0) { ok = false; break; } len = lengths[i - 1]; rep = 3 + s.bits(2); }
          else if (sym == 17) rep = 3 + s.bits(3);
          else rep = 11 + s.bits(7);
          if (i + rep > nlen + ndist) { ok = false; break; }
          while (rep--) lengths[i++] = len;
        }
      }
      if (!ok) break;
      if (lengths[256] == 0) { ok = false; break; }
      int e = construct(*lc, lengths, nlen);
      if (e < 0 || (e > 0 && nlen - lc->count[0] != 1)) { ok = false; break; }
      e = construct(*dc, lengths + nlen, ndist);
      if (e < 0 || (e > 0 && ndist - dc->count[0] != 1)) { ok = false; break; }
      ok = infCodes(s, *lc, *dc);
    } else ok = false;
    if (s.err) ok = false;
  }
  if (ok && (s.wpos & 0x7FFF)) sink->feed(s.win, s.wpos & 0x7FFF);
  if (s.win) tagFree(s.win);
  free(lc); free(dc); free(lengths);
  return ok;
}

// ---------- PNG ----------
static uint32_t rd32(const uint8_t* b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }

struct PngRows : RowSink {
  int w = 0, h = 0, ct = 0, bd = 0, ch = 0, bpp = 0, y = 0;
  size_t stride = 0, fill = 0;
  uint8_t* cur = nullptr; uint8_t* prev = nullptr;
  const uint8_t* pal = nullptr; int palN = 0;
  const uint8_t* trns = nullptr; int trnsN = 0;
  Bins* bins = nullptr;

  void feed(const uint8_t* d, size_t n) override {
    while (n && y < h) {
      size_t take = stride + 1 - fill;
      if (take > n) take = n;
      memcpy(cur + fill, d, take);
      fill += take; d += take; n -= take;
      if (fill == stride + 1) {
        row();
        uint8_t* t = cur; cur = prev; prev = t;
        fill = 0; y++;
      }
    }
  }

  inline int sample(const uint8_t* r, int idx) {
    // Wert eines Kanals (0..255) an Stelle idx (Pixel*Kanaele + Kanal)
    if (bd == 8) return r[idx];
    if (bd == 16) return r[idx * 2];
    int bit = idx * bd;
    int v = (r[bit >> 3] >> (8 - bd - (bit & 7))) & ((1 << bd) - 1);
    return v;
  }

  void row() {
    uint8_t f = cur[0];
    uint8_t* r = cur + 1;
    const uint8_t* p = prev + 1;
    for (size_t i = 0; i < stride; i++) {
      int a = i >= (size_t)bpp ? r[i - bpp] : 0;
      int b = p[i];
      int c = i >= (size_t)bpp ? p[i - bpp] : 0;
      switch (f) {
        case 1: r[i] += a; break;
        case 2: r[i] += b; break;
        case 3: r[i] += (a + b) >> 1; break;
        case 4: {
          int pp = a + b - c, pa = abs(pp - a), pb = abs(pp - b), pc = abs(pp - c);
          r[i] += (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
          break;
        }
        default: break;
      }
    }
    // Zeile liegt komplett ausserhalb des Ausschnitts? Dann sparen wir uns die Umrechnung.
    if (y < bins->y0 || y >= bins->y0 + bins->side) return;
    int maxv = (bd < 8) ? (1 << bd) - 1 : 255;
    for (int x = bins->x0; x < bins->x0 + bins->side; x++) {
      int R, G, B, A = 255;
      if (ct == 3) {
        int i = sample(r, x);
        if (i < palN) { R = pal[i * 3]; G = pal[i * 3 + 1]; B = pal[i * 3 + 2]; } else R = G = B = 0;
        if (trns && i < trnsN) A = trns[i];
      } else if (ct == 0 || ct == 4) {
        int v = sample(r, x * ch) * 255 / maxv;
        R = G = B = v;
        if (ct == 4) A = sample(r, x * ch + 1);
      } else {
        R = sample(r, x * ch); G = sample(r, x * ch + 1); B = sample(r, x * ch + 2);
        if (ct == 6) A = sample(r, x * ch + 3);
      }
      if (A != 255) { R = R * A / 255; G = G * A / 255; B = B * A / 255; }   // auf Schwarz
      bins->add(x, y, R, G, B);
    }
  }
};

static bool decodePng(const uint8_t* data, uint32_t len, uint16_t* out, int N) {
  if (len < 33 || memcmp(data, "\x89PNG\r\n\x1a\n", 8)) return false;
  PngRows pr;
  uint8_t* idat = nullptr;
  size_t idatLen = 0;
  uint32_t pos = 8;
  bool haveHdr = false;
  int interlace = 0;
  while (pos + 12 <= len) {
    uint32_t cl = rd32(data + pos);
    const uint8_t* type = data + pos + 4;
    const uint8_t* d = data + pos + 8;
    if (cl > len - pos - 12) break;
    if (!memcmp(type, "IHDR", 4) && cl >= 13) {
      pr.w = rd32(d); pr.h = rd32(d + 4); pr.bd = d[8]; pr.ct = d[9]; interlace = d[12];
      haveHdr = true;
    } else if (!memcmp(type, "PLTE", 4)) { pr.pal = d; pr.palN = cl / 3; }
    else if (!memcmp(type, "tRNS", 4)) { pr.trns = d; pr.trnsN = cl; }
    else if (!memcmp(type, "IDAT", 4)) {
      uint8_t* nb = (uint8_t*)tagRealloc(idat, idatLen + cl);
      if (!nb) { tagFree(idat); return false; }
      idat = nb;
      memcpy(idat + idatLen, d, cl);
      idatLen += cl;
    } else if (!memcmp(type, "IEND", 4)) break;
    pos += 12 + cl;
  }
  bool ok = false;
  static const int CH[7] = {1, 0, 3, 1, 2, 0, 4};
  if (haveHdr && idat && !interlace && pr.ct <= 6 && CH[pr.ct] && pr.w > 0 && pr.h > 0 &&
      (pr.bd == 1 || pr.bd == 2 || pr.bd == 4 || pr.bd == 8 || pr.bd == 16)) {
    pr.ch = CH[pr.ct];
    int bitsPerPixel = pr.ch * pr.bd;
    pr.bpp = bitsPerPixel >= 8 ? bitsPerPixel / 8 : 1;
    pr.stride = ((size_t)pr.w * bitsPerPixel + 7) / 8;
    pr.cur = (uint8_t*)tagAlloc(pr.stride + 1);
    pr.prev = (uint8_t*)tagAlloc(pr.stride + 1);
    Bins bins;
    if (pr.cur && pr.prev && bins.init(N, pr.w, pr.h)) {
      memset(pr.prev, 0, pr.stride + 1);
      pr.bins = &bins;
      // Auch wenn das Ende fehlt: was dekodiert wurde, reicht oft fuer ein Vorschaubild
      inflateZlib(idat, idatLen, &pr);
      if (pr.y > 0) { bins.finish(out); ok = true; }
    }
    if (pr.cur) tagFree(pr.cur);
    if (pr.prev) tagFree(pr.prev);
  }
  tagFree(idat);
  return ok;
}

bool decodeCover(uint8_t* data, uint32_t len, uint16_t* out, int N) {
  if (!data || len < 16) return false;
  if (data[0] == 0xFF && data[1] == 0xD8) return decodeJpeg(data, len, out, N);
  if (data[0] == 0x89 && data[1] == 'P') return decodePng(data, len, out, N);
  return false;
}
