// ===== Zeichenhilfen =====
#include "ui.h"
#include "config.h"
#include "library.h"

static GFXcanvas16* lineCv = nullptr;   // Hilfsflaeche fuer abgeschnittenen Text
static const int LINE_W = 320;

void uiBegin() {
  lineCv = new GFXcanvas16(LINE_W, 24);
  lineCv->setTextWrap(false);
  lineCv->cp437(true);
}

// ---------- Text ----------
// Latin-1 (U+00A0..U+00FF) -> CP437
static const uint8_t LATIN1_CP437[96] = {
  ' ', 0xAD, 0x9B, 0x9C, '?', 0x9D, '|', 0x15, '"', 'c', 0xA6, 0xAE, 0xAA, '-', 'r', '-',
  0xF8, 0xF1, 0xFD, '3', '\'', 0xE6, 0x14, 0xFA, ',', '1', 0xA7, 0xAF, 0xAC, 0xAB, '?', 0xA8,
  'A', 'A', 'A', 'A', 0x8E, 0x8F, 0x92, 0x80, 'E', 0x90, 'E', 'E', 'I', 'I', 'I', 'I',
  'D', 0xA5, 'O', 'O', 'O', 'O', 0x99, 'x', 'O', 'U', 'U', 'U', 0x9A, 'Y', 'P', 0xE1,
  0x85, 0xA0, 0x83, 'a', 0x84, 0x86, 0x91, 0x87, 0x8A, 0x82, 0x88, 0x89, 0x8D, 0xA1, 0x8C, 0x8B,
  'd', 0xA4, 0x95, 0xA2, 0x93, 'o', 0x94, 0xF6, 'o', 0x97, 0xA3, 0x96, 0x81, 'y', 'p', 0x98
};

void toCp437(const char* in, char* out, size_t max) {
  size_t o = 0;
  const uint8_t* p = (const uint8_t*)(in ? in : "");
  while (*p && o + 1 < max) {
    uint32_t cp;
    uint8_t c = *p;
    if (c < 0x80) { cp = c; p++; }
    else if ((c & 0xE0) == 0xC0 && p[1]) { cp = ((c & 0x1F) << 6) | (p[1] & 0x3F); p += 2; }
    else if ((c & 0xF0) == 0xE0 && p[1] && p[2]) { cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3; }
    else if ((c & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) { cp = '?'; p += 4; }
    else { cp = '?'; p++; }
    uint8_t ch;
    if (cp < 0x20) ch = ' ';
    else if (cp < 0x7F) ch = cp;
    else if (cp >= 0xA0 && cp <= 0xFF) ch = LATIN1_CP437[cp - 0xA0];
    else if (cp == 0x2018 || cp == 0x2019 || cp == 0x201A) ch = '\'';
    else if (cp == 0x201C || cp == 0x201D || cp == 0x201E) ch = '"';
    else if (cp == 0x2013 || cp == 0x2014) ch = '-';
    else if (cp == 0x2026) { if (o + 3 < max) { out[o++] = '.'; out[o++] = '.'; } ch = '.'; }
    else if (cp == 0x20AC) ch = 'E';
    else ch = '?';
    out[o++] = (char)ch;
  }
  out[o] = 0;
}

int textWidth(const char* s, int size) { return strlen(s) * 6 * size; }

void drawTextClipped(int x, int y, int w, const char* s, int size, uint16_t fg, uint16_t bg, int offset) {
  int h = 8 * size;
  if (w > LINE_W) w = LINE_W;
  lineCv->fillRect(0, 0, w, h, bg);
  lineCv->setTextSize(size);
  lineCv->setTextColor(fg);
  lineCv->setCursor(-offset, 0);
  lineCv->print(s);
  uint16_t* buf = lineCv->getBuffer();
  for (int r = 0; r < h; r++) canvas->drawRGBBitmap(x, y + r, buf + r * LINE_W, w, 1);
}

void drawTextCentered(int cx, int y, const char* utf8, int size, uint16_t fg) {
  char cp[128];
  toCp437(utf8, cp, sizeof(cp));
  canvas->setTextSize(size);
  canvas->setTextColor(fg);
  canvas->setCursor(cx - textWidth(cp, size) / 2, y);
  canvas->print(cp);
}

int marqueeOffset(int textW, int boxW, uint32_t since) {
  int over = textW - boxW;
  if (over <= 0) return 0;
  const uint32_t PAUSE = 1200;
  uint32_t run = over * 1000 / 40;   // 40 Pixel pro Sekunde
  uint32_t cycle = PAUSE + run + PAUSE;
  uint32_t t = since % cycle;
  if (t < PAUSE) return 0;
  if (t < PAUSE + run) return (t - PAUSE) * 40 / 1000;
  return over;
}

uint16_t blend565(uint16_t a, uint16_t b, uint8_t t) {
  int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
  int br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
  int r = ar + ((br - ar) * t) / 255, g = ag + ((bg - ag) * t) / 255, bl = ab + ((bb - ab) * t) / 255;
  return (r << 11) | (g << 5) | bl;
}

uint16_t darken565(uint16_t c, uint8_t f) { return blend565(0, c, f); }

// ---------- Symbole (aus Grundformen, skalierbar) ----------
void drawIcon(IconId id, int x, int y, int s, uint16_t c, uint16_t bg) {
  auto X = [&](float f) { return x + (int)(f * s + 0.5f); };
  auto Y = [&](float f) { return y + (int)(f * s + 0.5f); };
  int t = s >= 14 ? 2 : 1;   // Liniendicke
  switch (id) {
    case IC_PLAY:
      canvas->fillTriangle(X(0.2), Y(0.08), X(0.2), Y(0.92), X(0.9), Y(0.5), c);
      break;
    case IC_PAUSE:
      canvas->fillRect(X(0.18), Y(0.1), X(0.42) - X(0.18), Y(0.9) - Y(0.1), c);
      canvas->fillRect(X(0.58), Y(0.1), X(0.82) - X(0.58), Y(0.9) - Y(0.1), c);
      break;
    case IC_NEXT:
      canvas->fillTriangle(X(0.05), Y(0.12), X(0.05), Y(0.88), X(0.5), Y(0.5), c);
      canvas->fillTriangle(X(0.45), Y(0.12), X(0.45), Y(0.88), X(0.88), Y(0.5), c);
      canvas->fillRect(X(0.85), Y(0.12), t + 1, Y(0.88) - Y(0.12), c);
      break;
    case IC_PREV:
      canvas->fillTriangle(X(0.95), Y(0.12), X(0.95), Y(0.88), X(0.5), Y(0.5), c);
      canvas->fillTriangle(X(0.55), Y(0.12), X(0.55), Y(0.88), X(0.12), Y(0.5), c);
      canvas->fillRect(X(0.08), Y(0.12), t + 1, Y(0.88) - Y(0.12), c);
      break;
    case IC_SHUFFLE:
      for (int k = 0; k < t; k++) {
        canvas->drawLine(X(0), Y(0.25) + k, X(0.3), Y(0.25) + k, c);
        canvas->drawLine(X(0.3), Y(0.25) + k, X(0.65), Y(0.75) + k, c);
        canvas->drawLine(X(0.65), Y(0.75) + k, X(0.8), Y(0.75) + k, c);
        canvas->drawLine(X(0), Y(0.75) + k, X(0.3), Y(0.75) + k, c);
        canvas->drawLine(X(0.3), Y(0.75) + k, X(0.65), Y(0.25) + k, c);
        canvas->drawLine(X(0.65), Y(0.25) + k, X(0.8), Y(0.25) + k, c);
      }
      canvas->fillTriangle(X(1), Y(0.25), X(0.75), Y(0.05), X(0.75), Y(0.45), c);
      canvas->fillTriangle(X(1), Y(0.75), X(0.75), Y(0.55), X(0.75), Y(0.95), c);
      break;
    case IC_REPEAT:
    case IC_REPEAT1:
      for (int k = 0; k < t; k++) canvas->drawRoundRect(X(0.05) + k, Y(0.25) + k, X(0.95) - X(0.05) - 2 * k, Y(0.8) - Y(0.25) - 2 * k, s / 5, c);
      canvas->fillRect(X(0.45), Y(0.15), X(0.6) - X(0.45), Y(0.38) - Y(0.15), bg);
      canvas->fillTriangle(X(0.42), Y(0.05), X(0.42), Y(0.47), X(0.68), Y(0.26), c);
      if (id == IC_REPEAT1 && s >= 12) {
        canvas->setTextSize(1);
        canvas->setTextColor(c);
        canvas->setCursor(X(0.5) - 2, Y(0.36));
        canvas->print('1');
      }
      break;
    case IC_HEART: {
      int r = s / 4;
      canvas->fillCircle(X(0.28), Y(0.32), r, c);
      canvas->fillCircle(X(0.72), Y(0.32), r, c);
      canvas->fillTriangle(X(0.28) - r, Y(0.38), X(0.72) + r, Y(0.38), X(0.5), Y(0.95), c);
      break;
    }
    case IC_SPEAKER:
      canvas->fillRect(X(0.05), Y(0.35), X(0.3) - X(0.05), Y(0.65) - Y(0.35), c);
      canvas->fillTriangle(X(0.2), Y(0.5), X(0.55), Y(0.1), X(0.55), Y(0.9), c);
      canvas->fillRect(X(0.7), Y(0.35), t, Y(0.65) - Y(0.35), c);
      canvas->fillRect(X(0.88), Y(0.2), t, Y(0.8) - Y(0.2), c);
      break;
    case IC_LOCK:
      canvas->fillRoundRect(X(0.15), Y(0.45), X(0.85) - X(0.15), Y(0.95) - Y(0.45), 2, c);
      for (int k = 0; k < t; k++) canvas->drawRoundRect(X(0.3) + k, Y(0.08) + k, X(0.7) - X(0.3) - 2 * k, Y(0.6) - Y(0.08), s / 4, c);
      canvas->fillRect(X(0.47), Y(0.6), t, Y(0.8) - Y(0.6), bg);
      break;
    case IC_DISC:
      canvas->fillCircle(X(0.5), Y(0.5), s * 0.45f, c);
      canvas->fillCircle(X(0.5), Y(0.5), s * 0.12f, bg);
      canvas->drawCircle(X(0.5), Y(0.5), s * 0.3f, bg);
      break;
    case IC_PERSON:
      canvas->fillCircle(X(0.5), Y(0.3), s * 0.2f, c);
      canvas->fillRoundRect(X(0.18), Y(0.58), X(0.82) - X(0.18), Y(0.98) - Y(0.58), s / 4, c);
      break;
    case IC_LIST:
      for (int k = 0; k < 3; k++) {
        float fy = 0.2f + k * 0.3f;
        canvas->fillCircle(X(0.12), Y(fy), t, c);
        canvas->fillRect(X(0.3), Y(fy) - t / 2, X(0.95) - X(0.3), t + 1, c);
      }
      break;
    case IC_BOOK:
      canvas->fillRect(X(0.05), Y(0.15), X(0.47) - X(0.05), Y(0.88) - Y(0.15), c);
      canvas->fillRect(X(0.53), Y(0.15), X(0.95) - X(0.53), Y(0.88) - Y(0.15), c);
      canvas->drawFastHLine(X(0.12), Y(0.35), X(0.4) - X(0.12), bg);
      canvas->drawFastHLine(X(0.6), Y(0.35), X(0.88) - X(0.6), bg);
      canvas->drawFastHLine(X(0.12), Y(0.55), X(0.4) - X(0.12), bg);
      canvas->drawFastHLine(X(0.6), Y(0.55), X(0.88) - X(0.6), bg);
      break;
    case IC_MIC:
      canvas->fillRoundRect(X(0.33), Y(0.02), X(0.67) - X(0.33), Y(0.6) - Y(0.02), s / 6 + 1, c);
      for (int k = 0; k < t; k++) canvas->drawCircle(X(0.5), Y(0.38), s * 0.3f - k, c);
      canvas->fillRect(X(0.12), Y(0.05), X(0.88) - X(0.12), Y(0.38) - Y(0.05), bg);
      canvas->fillRoundRect(X(0.33), Y(0.02), X(0.67) - X(0.33), Y(0.6) - Y(0.02), s / 6 + 1, c);
      canvas->fillRect(X(0.47), Y(0.68), t + 1, Y(0.9) - Y(0.68), c);
      canvas->fillRect(X(0.28), Y(0.88), X(0.72) - X(0.28), t + 1, c);
      break;
    case IC_NOTE:
      canvas->fillCircle(X(0.3), Y(0.78), s * 0.17f, c);
      canvas->fillRect(X(0.42), Y(0.1), t + 1, Y(0.78) - Y(0.1), c);
      canvas->fillTriangle(X(0.42), Y(0.1), X(0.85), Y(0.28), X(0.42), Y(0.42), c);
      break;
    case IC_GEAR:
      for (int k = 0; k < 8; k++) {
        float a = k * PI / 4;
        canvas->fillCircle(X(0.5 + 0.36 * cos(a)), Y(0.5 + 0.36 * sin(a)), s / 9 + 1, c);
      }
      canvas->fillCircle(X(0.5), Y(0.5), s * 0.33f, c);
      canvas->fillCircle(X(0.5), Y(0.5), s * 0.13f, bg);
      break;
    case IC_RESUME:
      canvas->fillRect(X(0.1), Y(0.1), t + 1, Y(0.9) - Y(0.1), c);
      canvas->fillTriangle(X(0.35), Y(0.1), X(0.35), Y(0.9), X(0.95), Y(0.5), c);
      break;
    case IC_FOLDER:
      canvas->fillRoundRect(X(0.05), Y(0.15), X(0.45) - X(0.05), Y(0.35) - Y(0.15), 2, c);
      canvas->fillRoundRect(X(0.05), Y(0.28), X(0.95) - X(0.05), Y(0.88) - Y(0.28), 2, c);
      break;
    case IC_INFO:
      canvas->fillCircle(X(0.5), Y(0.5), s * 0.45f, c);
      canvas->fillRect(X(0.44), Y(0.42), X(0.56) - X(0.44) + 1, Y(0.78) - Y(0.42), bg);
      canvas->fillCircle(X(0.5), Y(0.27), s / 14 + 1, bg);
      break;
    case IC_KEYS:
      for (int k = 0; k < 4; k++) canvas->fillRoundRect(X(0.05 + (k % 2) * 0.5), Y(0.05 + (k / 2) * 0.5), X(0.4) - X(0), Y(0.4) - Y(0), 2, c);
      break;
    case IC_REFRESH:
      for (int k = 0; k < t; k++) canvas->drawCircle(X(0.5), Y(0.5), s * 0.38f - k, c);
      canvas->fillRect(X(0.5), Y(0.0), X(1) - X(0.5), Y(0.5) - Y(0), bg);
      canvas->fillTriangle(X(0.5), Y(0.0), X(0.5), Y(0.3), X(0.78), Y(0.13), c);
      break;
    case IC_SUN:
      canvas->fillCircle(X(0.5), Y(0.5), s * 0.22f, c);
      for (int k = 0; k < 8; k++) {
        float a = k * PI / 4;
        canvas->drawLine(X(0.5 + 0.32 * cos(a)), Y(0.5 + 0.32 * sin(a)), X(0.5 + 0.46 * cos(a)), Y(0.5 + 0.46 * sin(a)), c);
      }
      break;
    case IC_MOON:
      canvas->fillCircle(X(0.5), Y(0.5), s * 0.4f, c);
      canvas->fillCircle(X(0.68), Y(0.38), s * 0.33f, bg);
      break;
    case IC_HEADPHONES:
      for (int k = 0; k < t; k++) canvas->drawCircle(X(0.5), Y(0.55), s * 0.4f - k, c);
      canvas->fillRect(X(0.0), Y(0.55), s, Y(1) - Y(0.55), bg);
      canvas->fillRoundRect(X(0.05), Y(0.5), X(0.3) - X(0.05), Y(0.95) - Y(0.5), 2, c);
      canvas->fillRoundRect(X(0.7), Y(0.5), X(0.95) - X(0.7), Y(0.95) - Y(0.5), 2, c);
      break;
    case IC_WIFI: {
      // drei Boegen ueber einem Punkt
      int cx = X(0.5), cy = Y(0.88);
      int R = (int)(s * 0.8f);
      for (int r = R; r > s * 0.2f; r -= max(3, (int)(s * 0.27f))) {
        for (int k = 0; k < max(1, t); k++) canvas->drawCircle(cx, cy, r - k, c);
      }
      canvas->fillRect(cx - R - 2, cy + 1, 2 * R + 4, R + 2, bg);
      canvas->fillTriangle(cx, cy, cx - R - 2, cy - R - 2, cx - R - 2, cy, bg);
      canvas->fillTriangle(cx, cy, cx + R + 2, cy - R - 2, cx + R + 2, cy, bg);
      canvas->fillCircle(cx, cy - 1, max(1, (int)(s * 0.1f)), c);
      break;
    }
    default: break;
  }
}

void drawTile(int x, int y, int s, IconId id, uint16_t tileCol) {
  canvas->fillRoundRect(x, y, s, s, 6, tileCol);
  int is = s * 6 / 10;
  drawIcon(id, x + (s - is) / 2, y + (s - is) / 2, is, COL_TXT_SEL, tileCol);
}

// ---------- kleine Cover mit Zwischenspeicher ----------
struct ThumbSlot {
  uint32_t key = 0;
  uint32_t used = 0;
  bool ok = false;
  uint16_t* px = nullptr;
};
static const int THUMB_SLOTS = 48;
static ThumbSlot slots[THUMB_SLOTS];
static uint32_t useCounter = 0;

static ThumbSlot* getThumb(uint32_t key) {
  ThumbSlot* oldest = &slots[0];
  for (auto& s : slots) {
    if (s.key == key && s.px) { s.used = ++useCounter; return &s; }
    if (s.used < oldest->used) oldest = &s;
  }
  if (!oldest->px) oldest->px = (uint16_t*)ps_malloc(THUMB * THUMB * 2);
  if (!oldest->px) return nullptr;
  oldest->key = key;
  oldest->used = ++useCounter;
  oldest->ok = lib.loadThumb(key, oldest->px);
  return oldest;
}

void drawCoverThumb(int x, int y, uint32_t key, IconId fallback, uint16_t bgc) {
  ThumbSlot* s = key ? getThumb(key) : nullptr;
  if (s && s->ok) {
    canvas->drawRGBBitmap(x, y, s->px, THUMB, THUMB);
    // abgerundete Ecken andeuten
    canvas->drawPixel(x, y, bgc);
    canvas->drawPixel(x + THUMB - 1, y, bgc);
    canvas->drawPixel(x, y + THUMB - 1, bgc);
    canvas->drawPixel(x + THUMB - 1, y + THUMB - 1, bgc);
  } else {
    drawTile(x, y, THUMB, fallback, COL_PANEL);
  }
}
