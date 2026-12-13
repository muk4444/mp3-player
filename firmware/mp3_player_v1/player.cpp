// ===== Wiedergabe =====
#include "player.h"
#include "config.h"
#include "library.h"
#include <Audio.h>
#include <Wire.h>
#include <Adafruit_TLV320DAC3100.h>
#include <Preferences.h>
#include <SD_MMC.h>
#include <algorithm>
#include <set>

static Audio audio;
static Adafruit_TLV320DAC3100 codec;
static Preferences prefs;

// ---------- Befehle an den Audio-Task ----------
// Alle Aufrufe der Audio-Bibliothek laufen in einem eigenen Task, die Oberflaeche schickt nur Befehle.
enum CmdType : uint8_t { CMD_PLAY, CMD_PAUSE, CMD_STOP, CMD_VOLUME, CMD_SEEK_TO, CMD_SEEK_BY, CMD_MUTE };
struct Cmd {
  CmdType type;
  int32_t arg;
  char path[256];
};
static QueueHandle_t cmdQueue;
static volatile bool eofFlag = false;
static volatile bool startFailed = false;
static volatile bool audioRunning = false;

static void audioInfo(Audio::msg_t m) {
  if (m.e == Audio::evt_eof) eofFlag = true;
  else if (m.e == Audio::evt_info || m.e == Audio::evt_log) Serial.printf("[audio] %s\n", m.msg ? m.msg : "");
}

static void audioTask(void*) {
  Cmd c;
  for (;;) {
    while (xQueueReceive(cmdQueue, &c, 0) == pdTRUE) {
      switch (c.type) {
        case CMD_PLAY:
          audio.stopSong();
          eofFlag = false;
          if (!audio.connecttoFS(SD_MMC, c.path, c.arg > 0 ? c.arg : -1)) startFailed = true;
          break;
        case CMD_PAUSE:   audio.pauseResume(); break;
        case CMD_STOP:    audio.stopSong(); break;
        case CMD_VOLUME:  audio.setVolume(c.arg); break;
        case CMD_MUTE:    audio.setMute(c.arg != 0); break;
        case CMD_SEEK_TO: audio.setAudioPlayTime(c.arg); break;
        case CMD_SEEK_BY: audio.setTimeOffset(c.arg); break;
      }
    }
    audio.loop();
    audioRunning = audio.isRunning();
    vTaskDelay(1);
  }
}

static void send(CmdType t, int32_t arg = 0, const char* path = nullptr) {
  Cmd c;
  c.type = t;
  c.arg = arg;
  c.path[0] = 0;
  if (path) strlcpy(c.path, path, sizeof(c.path));
  xQueueSend(cmdQueue, &c, pdMS_TO_TICKS(100));
}

// ---------- DAC TLV320DAC3100 ----------
// Die Audio-Bibliothek gibt immer 48 kHz mit 32-Bit-Slots aus: BCLK = 64 * 48 kHz = 3,072 MHz.
// PLL aus BCLK: 3,072 MHz * J(32) = 98,304 MHz = 2048 * fs, NDAC 8, MDAC 2, DOSR 128 -> fs.
static bool dacOk = false;
static bool hpPlugged = false;

static bool initDac() {
  if (DAC_RESET >= 0) {
    pinMode(DAC_RESET, OUTPUT);
    digitalWrite(DAC_RESET, LOW);
    delay(10);
    digitalWrite(DAC_RESET, HIGH);
    delay(10);
  }
  Wire.begin(I2C_SDA, I2C_SCL);
  if (!codec.begin()) return false;
  bool ok = true;
  ok &= codec.setCodecInterface(TLV320DAC3100_FORMAT_I2S, TLV320DAC3100_DATA_LEN_32);
  ok &= codec.setCodecClockInput(TLV320DAC3100_CODEC_CLKIN_PLL);
  ok &= codec.setPLLClockInput(TLV320DAC3100_PLL_CLKIN_BCLK);
  ok &= codec.setPLLValues(1, 1, 32, 0);
  ok &= codec.setNDAC(true, 8);
  ok &= codec.setMDAC(true, 2);
  ok &= codec.setDOSR(128);
  ok &= codec.powerPLL(true);
  ok &= codec.setDACDataPath(true, true, TLV320_DAC_PATH_NORMAL, TLV320_DAC_PATH_NORMAL, TLV320_VOLUME_STEP_1SAMPLE);
  ok &= codec.configureAnalogInputs(TLV320_DAC_ROUTE_MIXER, TLV320_DAC_ROUTE_MIXER, false, false, false, false);
  ok &= codec.setDACVolumeControl(false, false, TLV320_VOL_INDEPENDENT);
  ok &= codec.setChannelVolume(false, 0);
  ok &= codec.setChannelVolume(true, 0);
  ok &= codec.configureHeadphoneDriver(true, true, TLV320_HP_COMMON_1_65V, false);
  ok &= codec.configureHPL_PGA(0, true);
  ok &= codec.configureHPR_PGA(0, true);
  ok &= codec.setHPLVolume(true, 0);
  ok &= codec.setHPRVolume(true, 0);
  ok &= codec.enableSpeaker(true);
  ok &= codec.configureSPK_PGA(TLV320_SPK_GAIN_6DB, true);
  ok &= codec.setSPKVolume(true, 0);
  ok &= codec.setHeadsetDetect(true);
  if (!ok) Serial.println("DAC: nicht alle Einstellungen wurden angenommen");
  return true;
}

// ---------- Zustand ----------
static std::vector<uint32_t> queue;      // Titel in Originalreihenfolge
static std::vector<uint32_t> order;      // Abspielreihenfolge (Indizes in queue)
static int  pos = -1;                    // Stelle in order
static bool isActive = false, isPaused = false, isShuffle = false, isMuted = false;
static RepeatMode repeatMode = REPEAT_OFF;
static int  vol = 12;
static uint32_t changeCount = 0;
static int  failCount = 0;

static std::set<uint32_t> favSet;        // am Player markierte Favoriten (Titelindizes)
static std::vector<String> favPaths;

struct ResumeEntry { String dir, track; uint32_t sec; };
static std::vector<ResumeEntry> resumes;
static uint32_t lastResumeSave = 0;

static String sysFile(const char* name) { return sdPath((String(SYS_DIR "/") + name).c_str()); }

static void saveFavorites() {
  FILE* f = fopen(sysFile("favoriten.m3u8").c_str(), "wb");
  if (!f) return;
  fputs("#EXTM3U\n", f);
  for (auto& p : favPaths) { fputs(p.c_str(), f); fputc('\n', f); }
  fclose(f);
}

static void loadFavorites() {
  favPaths.clear();
  FILE* f = fopen(sysFile("favoriten.m3u8").c_str(), "rb");
  if (!f) return;
  char line[300];
  while (fgets(line, sizeof(line), f)) {
    size_t n = strcspn(line, "\r\n");
    line[n] = 0;
    if (n && line[0] != '#') favPaths.push_back(String(line));
  }
  fclose(f);
}

static void saveResumes() {
  FILE* f = fopen(sysFile("positionen.tsv").c_str(), "wb");
  if (!f) return;
  for (auto& r : resumes) fprintf(f, "%s\t%s\t%lu\n", r.dir.c_str(), r.track.c_str(), (unsigned long)r.sec);
  fclose(f);
}

static void loadResumes() {
  resumes.clear();
  FILE* f = fopen(sysFile("positionen.tsv").c_str(), "rb");
  if (!f) return;
  char line[600];
  while (fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = 0;
    char* a = strchr(line, '\t');
    if (!a) continue;
    *a++ = 0;
    char* b = strchr(a, '\t');
    if (!b) continue;
    *b++ = 0;
    resumes.push_back({String(line), String(a), (uint32_t)strtoul(b, nullptr, 10)});
  }
  fclose(f);
}

static bool isBook(uint32_t t) {
  uint8_t s = lib.tracks[t].section;
  return s == SEC_HOERBUECHER || s == SEC_PODCASTS;
}

static void rememberPosition(bool force) {
  if (!isActive || Player::current() < 0 || !isBook(Player::current())) return;
  if (!force && millis() - lastResumeSave < 10000) return;
  lastResumeSave = millis();
  const Track& t = lib.tracks[Player::current()];
  String dir = lib.str(lib.dirs[t.dir].path);
  String path = lib.str(t.path);
  uint32_t sec = Player::position();
  for (auto& r : resumes) {
    if (r.dir == dir) { r.track = path; r.sec = sec; saveResumes(); return; }
  }
  resumes.push_back({dir, path, sec});
  saveResumes();
}

static void savePrefs() {
  prefs.putUChar("vol", vol);
  prefs.putBool("shuffle", isShuffle);
  prefs.putUChar("repeat", repeatMode);
}

static void startCurrent(uint32_t startSec) {
  if (pos < 0 || pos >= (int)order.size()) { Player::stop(); return; }
  uint32_t t = queue[order[pos]];
  isActive = true;
  isPaused = false;
  changeCount++;
  send(CMD_PLAY, startSec, lib.str(lib.tracks[t].path));
}

static void buildOrder(int keepFirst) {
  order.resize(queue.size());
  for (size_t i = 0; i < order.size(); i++) order[i] = i;
  if (isShuffle && !order.empty()) {
    for (size_t i = order.size() - 1; i > 0; i--) std::swap(order[i], order[esp_random() % (i + 1)]);
    if (keepFirst >= 0) {
      auto it = std::find(order.begin(), order.end(), (uint32_t)keepFirst);
      std::iter_swap(order.begin(), it);
    }
  }
}

// ---------- oeffentliche Funktionen ----------
namespace Player {

void begin() {
  prefs.begin("player", false);
  vol = prefs.getUChar("vol", 12);
  isShuffle = prefs.getBool("shuffle", false);
  repeatMode = (RepeatMode)prefs.getUChar("repeat", REPEAT_OFF);

  dacOk = initDac();
  Serial.println(dacOk ? "DAC gefunden" : "DAC NICHT gefunden (I2C pruefen)");

  Audio::audio_info_callback = audioInfo;
  audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
  audio.setOutputSampleRate(Audio::SR_48000);   // feste Rate, passend zur PLL des DAC
  audio.setVolumeSteps(VOL_MAX);
  audio.setVolume(vol);
  audio.setAudioTaskCore(1);                     // Kern 0 gehoert dem Scrollrad

  cmdQueue = xQueueCreate(6, sizeof(Cmd));
  xTaskCreatePinnedToCore(audioTask, "audio", 8192, nullptr, 3, nullptr, 1);
  reloadAfterScan();
}

void reloadAfterScan() {
  stop();
  queue.clear();
  order.clear();
  loadFavorites();
  favSet.clear();
  for (auto& p : favPaths) {
    int i = lib.findTrack(p.c_str());
    if (i >= 0) favSet.insert(i);
  }
  loadResumes();
}

void update() {
  if (startFailed) {
    startFailed = false;
    // Datei laesst sich nicht abspielen: weiter zum naechsten Titel (aber nicht endlos)
    if (++failCount < (int)queue.size() && failCount < 20) next();
    else stop();
  }
  if (eofFlag) {
    eofFlag = false;
    failCount = 0;
    if (repeatMode == REPEAT_ONE) startCurrent(0);
    else if (pos + 1 < (int)order.size()) { pos++; startCurrent(0); }
    else if (repeatMode == REPEAT_ALL && !order.empty()) {
      if (isShuffle) buildOrder(-1);
      pos = 0;
      startCurrent(0);
    } else {
      // Ende der Liste: Hoerbuch am Ende merken, dann anhalten
      rememberPosition(true);
      stop();
    }
  }
  if (isActive && !isPaused && position() > 2) failCount = 0;
  rememberPosition(false);

  static uint32_t lastHp = 0;
  if (dacOk && millis() - lastHp > 500) {
    lastHp = millis();
    bool hp = codec.getHeadsetStatus() != TLV320_HEADSET_NONE;
    if (hp != hpPlugged) {
      hpPlugged = hp;
      codec.enableSpeaker(!hp);   // Kopfhoerer eingesteckt -> Lautsprecher aus
    }
  }
}

void play(const std::vector<uint32_t>& list, int startIdx, uint32_t startSec) {
  if (list.empty()) return;
  rememberPosition(true);
  queue = list;
  if (startIdx < 0 || startIdx >= (int)queue.size()) startIdx = 0;
  buildOrder(startIdx);
  pos = isShuffle ? 0 : startIdx;
  failCount = 0;
  startCurrent(startSec);
}

void playShuffled(const std::vector<uint32_t>& list) {
  if (list.empty()) return;
  isShuffle = true;
  savePrefs();
  play(list, esp_random() % list.size());
}

void playPause() {
  if (!isActive) {
    if (!order.empty()) { if (pos < 0) pos = 0; startCurrent(0); }
    return;
  }
  isPaused = !isPaused;
  send(CMD_PAUSE);
  if (isPaused) rememberPosition(true);
}

void next() {
  if (order.empty()) return;
  rememberPosition(true);
  if (pos + 1 < (int)order.size()) pos++;
  else {
    if (isShuffle) buildOrder(-1);
    pos = 0;   // am Ende wieder von vorn
  }
  startCurrent(0);
}

void prev() {
  if (order.empty()) return;
  if (position() > 3) { seekTo(0); return; }
  rememberPosition(true);
  if (pos > 0) pos--;
  else if (repeatMode == REPEAT_ALL) pos = order.size() - 1;
  startCurrent(0);
}

void stop() {
  rememberPosition(true);
  if (cmdQueue) send(CMD_STOP);
  isActive = false;
  isPaused = false;
  changeCount++;
}

void seekTo(uint32_t sec) {
  if (!isActive) return;
  if (isPaused) { isPaused = false; send(CMD_PAUSE); }
  send(CMD_SEEK_TO, sec);
}

void seekBy(int sec) {
  if (!isActive) return;
  int32_t t = (int32_t)position() + sec;
  if (t < 0) t = 0;
  uint32_t d = duration();
  if (d && t >= (int32_t)d) t = d - 1;
  seekTo(t);
}

void setVolume(int v) {
  vol = constrain(v, 0, VOL_MAX);
  send(CMD_VOLUME, vol);
  if (isMuted && vol > 0) setMute(false);
  prefs.putUChar("vol", vol);
}
int volume() { return vol; }
void setMute(bool m) { isMuted = m; send(CMD_MUTE, m); }
bool muted() { return isMuted; }

void setShuffle(bool on) {
  if (on == isShuffle) return;
  isShuffle = on;
  savePrefs();
  if (order.empty() || pos < 0) return;
  uint32_t cur = order[pos];
  buildOrder(on ? (int)cur : -1);
  pos = on ? 0 : cur;
}
bool shuffle() { return isShuffle; }

void setRepeat(RepeatMode m) { repeatMode = m; savePrefs(); }
RepeatMode repeat() { return repeatMode; }
void cycleRepeat() { setRepeat((RepeatMode)((repeatMode + 1) % 3)); }

bool active() { return isActive; }
bool paused() { return isPaused; }
int32_t current() { return (pos >= 0 && pos < (int)order.size()) ? (int32_t)queue[order[pos]] : -1; }
uint32_t position() { return isActive ? audio.getAudioCurrentTime() : 0; }
uint32_t duration() { return isActive ? audio.getAudioFileDuration() : 0; }
uint32_t trackChangeCount() { return changeCount; }
int queuePos() { return pos; }
int queueSize() { return order.size(); }
const char* codecName() { return isActive ? audio.getCodecname() : ""; }
uint32_t bitrate() { return isActive ? audio.getBitRate() : 0; }
bool dacFound() { return dacOk; }
bool headphones() { return hpPlugged; }

bool isFavorite(uint32_t t) {
  return lib.tracks[t].section == SEC_FAVORITEN || favSet.count(t) > 0;
}

FavResult toggleFavorite(uint32_t t) {
  if (lib.tracks[t].section == SEC_FAVORITEN) return FAV_IN_FOLDER;   // liegt im Ordner: am PC entfernen
  String p = lib.str(lib.tracks[t].path);
  if (favSet.count(t)) {
    favSet.erase(t);
    favPaths.erase(std::remove(favPaths.begin(), favPaths.end(), p), favPaths.end());
    saveFavorites();
    return FAV_REMOVED;
  }
  favSet.insert(t);
  favPaths.push_back(p);
  saveFavorites();
  return FAV_ADDED;
}

std::vector<uint32_t> favoriteTracks() {
  std::vector<uint32_t> v = lib.favorites;
  for (uint32_t t : favSet) if (lib.tracks[t].section != SEC_FAVORITEN) v.push_back(t);
  std::sort(v.begin(), v.end(), [](uint32_t a, uint32_t b) {
    return Library::cmpFold(lib.str(lib.tracks[a].title), lib.str(lib.tracks[b].title)) < 0;
  });
  return v;
}

bool resumeInfo(uint32_t dir, uint32_t* track, uint32_t* sec) {
  String d = lib.str(lib.dirs[dir].path);
  for (auto& r : resumes) {
    if (r.dir == d) {
      int t = lib.findTrack(r.track.c_str());
      if (t < 0) return false;
      *track = t;
      *sec = r.sec;
      return true;
    }
  }
  return false;
}

}  // namespace Player
