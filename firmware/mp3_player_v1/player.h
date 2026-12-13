#pragma once
// ===== Wiedergabe: Warteschlange, Zufall, Wiederholen, Favoriten, Hoerbuch-Positionen =====
#include <Arduino.h>
#include <vector>

enum RepeatMode : uint8_t { REPEAT_OFF, REPEAT_ALL, REPEAT_ONE };

enum FavResult : uint8_t { FAV_ADDED, FAV_REMOVED, FAV_IN_FOLDER };

namespace Player {
  const int VOL_MAX = 21;

  void begin();                     // DAC und Audio starten (nach lib.scan())
  void update();                    // regelmaessig aus loop() aufrufen

  // Liste abspielen, ab Eintrag startIdx. startSec > 0: an dieser Stelle anfangen.
  void play(const std::vector<uint32_t>& list, int startIdx, uint32_t startSec = 0);
  void playShuffled(const std::vector<uint32_t>& list);   // alles zufaellig
  void playPause();
  void next();
  void prev();                      // > 3 s gespielt: Titelanfang, sonst vorheriger Titel
  void stop();
  void seekTo(uint32_t sec);
  void seekBy(int sec);

  void setVolume(int v);
  int  volume();
  void setMute(bool m);
  bool muted();

  void       setShuffle(bool on);
  bool       shuffle();
  void       setRepeat(RepeatMode m);
  RepeatMode repeat();
  void       cycleRepeat();

  bool     active();                // es ist ein Titel geladen
  bool     paused();
  int32_t  current();               // Titelindex oder -1
  uint32_t position();              // Sekunden
  uint32_t duration();              // Sekunden (0 = unbekannt)
  uint32_t trackChangeCount();      // zaehlt bei jedem Titelwechsel hoch
  int      queuePos();
  int      queueSize();
  const char* codecName();
  uint32_t bitrate();
  bool     dacFound();
  bool     headphones();

  // Favoriten (Ordner /Favoriten + am Player markierte Titel)
  bool      isFavorite(uint32_t track);
  FavResult toggleFavorite(uint32_t track);
  std::vector<uint32_t> favoriteTracks();

  // Hoerbuecher/Podcasts: gespeicherte Stelle pro Ordner
  bool resumeInfo(uint32_t dir, uint32_t* track, uint32_t* sec);
  void reloadAfterScan();           // Favoriten/Positionen den neuen Titelnummern zuordnen
}
