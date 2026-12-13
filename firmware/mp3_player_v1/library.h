#pragma once
// ===== Musikbibliothek auf der microSD-Karte =====
// Liest die Ordnerstruktur ein, merkt sich die Tags in einem Index auf der Karte
// (/.mp3player/index.tsv) und erzeugt kleine Coverbilder (/.mp3player/thumbs/).
#include <Arduino.h>
#include <vector>
#include <functional>

enum Section : uint8_t {
  SEC_ALBEN, SEC_KUENSTLER, SEC_PLAYLISTEN, SEC_FAVORITEN, SEC_HOERBUECHER, SEC_PODCASTS,
  SEC_SONSTIGE,   // alle anderen Ordner und Dateien direkt auf der Karte
  SEC_COUNT
};

struct Track {
  uint32_t path, title, artist, album, albumArtist;   // Offsets in den Textspeicher
  uint32_t size, mtime;
  uint32_t embCover;     // Schluessel des eingebetteten Covers (0 = keins)
  uint32_t cover;        // angezeigtes Cover: eingebettet oder Ordnerbild (0 = keins)
  uint32_t dir;          // Index in Library::dirs
  uint16_t trackNo, discNo;
  uint8_t  section;
};

struct Dir {
  uint32_t path;         // z.B. "/Alben/Abbey Road"
  int32_t  parent;
  uint32_t coverKey;     // Ordnerbild (cover.jpg, folder.jpg, ...) oder vom Elternordner geerbt
  uint32_t coverPath;    // Pfad dieses Bildes (0 = keins)
  uint8_t  section;
  uint8_t  depth;        // 0 = Kartenwurzel, 1 = Bereichsordner (z.B. /Alben)
};

// Eine Gruppe = ein Ordner mit Titeln (Album, Hoerbuch, Podcast, Playlist-Ordner)
struct Group {
  uint32_t dir;
  uint32_t label, sub;   // Anzeige: Albumname / Interpret
  uint32_t cover;
  uint8_t  section;
  std::vector<uint32_t> tracks;
};

struct Artist {
  uint32_t name;
  std::vector<uint32_t> tracks;
  std::vector<uint32_t> groups;
};

struct Playlist {
  uint32_t name;
  uint32_t path;         // .m3u-Datei (bei Playlist-Ordnern 0)
  int32_t  group;        // Playlist-Ordner: Index in groups, sonst -1
};

class Library {
public:
  std::vector<char>     pool;    // alle Texte hintereinander, jeweils mit \0
  std::vector<Track>    tracks;
  std::vector<Dir>      dirs;
  std::vector<Group>    groups;
  std::vector<Artist>   artists;
  std::vector<Playlist> playlists;
  std::vector<uint32_t> albumGroups, bookGroups, podcastGroups, favorites, allTitles;

  const char* str(uint32_t off) const { return &pool[off]; }

  bool mount();                                     // SD-Karte einhaengen, Ordner anlegen
  bool mounted() const { return isMounted; }
  void scan(std::function<void(int done, const char* name)> progress);

  std::vector<uint32_t> playlistTracks(int idx);    // Titel einer Playlist
  bool loadThumb(uint32_t key, uint16_t* out);      // kleines Cover (THUMB x THUMB)
  bool loadBigCover(uint32_t track, uint16_t* out, int n);  // grosses Cover fuer "Laeuft gerade"
  int  findTrack(const char* path);                 // Index oder -1

  static int  cmpFold(const char* a, const char* b);  // Vergleich ohne Gross/Klein und Akzente

private:
  bool isMounted = false;
  char drv[4] = "0:";
  std::vector<uint64_t> pathIndex, nameIndex, tailIndex;   // (Hash << 32) | Titelindex

  uint32_t addStr(const char* s, size_t n = (size_t)-1);
  void walk(const char* rel, int32_t parent, uint8_t section, int depth, std::function<void(int, const char*)>& progress);
  void addFile(const char* rel, uint32_t size, uint32_t mtime, uint32_t dir, uint8_t section);
  void buildViews();
  void saveIndex();
  void loadIndex();
  bool thumbExists(uint32_t key);
  void writeThumb(uint32_t key, uint8_t* data, uint32_t len);
};

extern Library lib;

// Voller Pfad fuer fopen() aus einem Pfad auf der Karte
String sdPath(const char* rel);
