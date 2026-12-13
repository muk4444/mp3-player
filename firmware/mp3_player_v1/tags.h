#pragma once
// ===== Tags (Titel, Interpret, Album, Cover) aus Audiodateien lesen =====
// Unterstuetzt: ID3v1/ID3v2.2-2.4 (MP3, AAC, WAV), MP4/M4A, FLAC, Ogg Vorbis/Opus, WAV LIST-INFO.
// Bewusst ohne Arduino-Abhaengigkeit, damit es sich auch auf dem PC testen laesst.
#include <stdint.h>
#include <stddef.h>
#include <string>

enum CoverKind : uint8_t {
  COVER_NONE = 0,
  COVER_FILE = 1,   // Bilddaten liegen am Stueck in der Datei (coverOff/coverLen)
  COVER_MEM  = 2    // Bilddaten wurden in den Speicher dekodiert (coverMem), z.B. Ogg/Base64
};

struct TagInfo {
  std::string title, artist, album, albumArtist;
  uint16_t track = 0, disc = 0;

  CoverKind coverKind = COVER_NONE;
  uint32_t  coverOff = 0, coverLen = 0;
  bool      coverUnsync = false;      // ID3-Unsynchronisation rueckgaengig machen
  uint8_t*  coverMem = nullptr;       // bei COVER_MEM: mit tagFree() freigeben
  uint32_t  coverMemLen = 0;

  ~TagInfo();
  void clearCover();
};

// Liest die Tags einer Datei (voller Pfad fuer fopen). false = Datei nicht lesbar.
bool readTags(const char* fullPath, TagInfo& t);

// Laedt die Coverdaten (max. maxLen Bytes) in einen neuen Puffer. Rueckgabe mit tagFree() freigeben.
uint8_t* loadCoverBytes(const char* fullPath, const TagInfo& t, uint32_t* len, uint32_t maxLen);

// Prueft-Schluessel fuer ein Cover: gleiche Bilder in mehreren Dateien -> gleicher Schluessel
uint32_t coverKey(const char* fullPath, const TagInfo& t);

// Hilfsfunktionen
uint32_t fnv1a(const void* data, size_t n, uint32_t h = 2166136261u);
void* tagAlloc(size_t n);   // grosse Puffer (auf dem ESP32 im PSRAM)
void* tagRealloc(void* p, size_t n);
void  tagFree(void* p);
