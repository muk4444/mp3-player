#pragma once
// ===== Zeichenhilfen: Text mit Umlauten, Symbole, Coverbilder =====
#include <Arduino.h>
#include <Adafruit_GFX.h>

// Farben (RGB565)
const uint16_t COL_BG      = 0x0000;  // schwarz
const uint16_t COL_PANEL   = 0x10A2;  // sehr dunkles Grau
const uint16_t COL_HL      = 0x1AD9;  // blau (Auswahlbalken)
const uint16_t COL_ACCENT  = 0x3D7F;  // hellblau
const uint16_t COL_TXT     = 0xAD55;  // grau
const uint16_t COL_TXT_SEL = 0xFFFF;  // weiss
const uint16_t COL_DIM     = 0x5ACB;  // dunkelgrau
const uint16_t COL_RED     = 0xF20A;  // Herz
const uint16_t COL_GREEN   = 0x2E89;

enum IconId : uint8_t {
  IC_NONE, IC_PLAY, IC_PAUSE, IC_NEXT, IC_PREV, IC_SHUFFLE, IC_REPEAT, IC_REPEAT1, IC_HEART,
  IC_SPEAKER, IC_LOCK, IC_DISC, IC_PERSON, IC_LIST, IC_BOOK, IC_MIC, IC_NOTE, IC_GEAR, IC_RESUME,
  IC_FOLDER, IC_INFO, IC_KEYS, IC_REFRESH, IC_SUN, IC_MOON, IC_HEADPHONES, IC_WIFI
};

extern GFXcanvas16* canvas;
extern int W, H;

void uiBegin();

// UTF-8 -> Zeichensatz der Adafruit-Schrift (CP437, mit Umlauten)
void toCp437(const char* in, char* out, size_t max);
int  textWidth(const char* cp437, int size);   // Pixelbreite

// Text in einem Fenster (x, y, w) zeichnen, links ab "offset" Pixel abgeschnitten
void drawTextClipped(int x, int y, int w, const char* cp437, int size, uint16_t fg, uint16_t bg, int offset = 0);
// Text zentriert
void drawTextCentered(int cx, int y, const char* utf8, int size, uint16_t fg);

// Lauftext-Versatz fuer zu lange Texte (Pause, laufen, Pause, zurueck)
int marqueeOffset(int textW, int boxW, uint32_t sinceMs);

void drawIcon(IconId id, int x, int y, int s, uint16_t col, uint16_t bg);
void drawTile(int x, int y, int s, IconId id, uint16_t tileCol);       // farbige Kachel mit Symbol
void drawCoverThumb(int x, int y, uint32_t key, IconId fallback, uint16_t bg);   // THUMB x THUMB

uint16_t blend565(uint16_t a, uint16_t b, uint8_t t);   // t = 0..255 (0 = a, 255 = b)
uint16_t darken565(uint16_t c, uint8_t f);              // f = 0..255
