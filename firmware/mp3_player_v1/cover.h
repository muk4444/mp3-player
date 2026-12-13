#pragma once
// ===== Coverbilder (JPEG, PNG) auf eine kleine quadratische Groesse bringen =====
#include <stdint.h>

// Dekodiert ein JPEG- oder PNG-Bild aus dem Speicher, schneidet die Mitte quadratisch aus
// und skaliert auf N x N Pixel (RGB565, wie es Adafruit GFX erwartet).
// Rueckgabe false, wenn das Format nicht unterstuetzt wird (z.B. BMP, Adam7-PNG).
bool decodeCover(uint8_t* data, uint32_t len, uint16_t* out, int N);
