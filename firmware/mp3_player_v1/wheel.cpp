// ===== Scrollrad (Spindelmotor einer 2,5"-Festplatte als Generator) =====
// Unveraendert aus scrollrad_liste.ino uebernommen (getestete Version vom 2026-12-04).
#include "wheel.h"
#include "config.h"

// =====================================================
// ===== Scrollrad: Einstellungen zum Feinjustieren =====
// =====================================================
static const int   WHEEL_PINS[3] = {WHEEL_U, WHEEL_V, WHEEL_W};
static const int   THRESH  = 8;      // mV, Schwelle gegen Rauschen (vorher 10)
static const int   HYST    = 4;      // mV, Hysterese pro Phase (vorher 5)
static const float FILTER  = 0.3f;   // Glaettung 0..1 (kleiner = ruhiger)

static const float STEPS_SLOW = 3.0f;  // Schritte pro Eintrag bei langsamem Drehen
static const float STEPS_FAST = 2.0f;  // Schritte pro Eintrag bei schnellem Drehen
static const float SLOW_DT    = 60.0f; // ms zwischen Schritten: ab hier "langsam"
static const float FAST_DT    = 15.0f; // ms zwischen Schritten: ab hier "schnell"
static const uint32_t IDLE_MS = 300;   // angefangenen Rest nach Pause verwerfen

// ===== Scrollrad: Erkennung der Motorschritte =====
static const int8_t WHEEL_SECTOR[8] = {-1, 0, 2, 1, 4, 5, 3, -1};
static float filt[3];
static bool  filtInit = false;
static int   bitState[3] = {0, 0, 0};
static int   lastSector = -1;

static int wheelReadAvg(int pin) {
  long s = 0;
  for (int i = 0; i < 8; i++) s += analogReadMilliVolts(pin);
  return s / 8;
}

// Liefert pro Motorschritt +1 oder -1, sonst 0
static int readWheelStep() {
  for (int i = 0; i < 3; i++) {
    float v = wheelReadAvg(WHEEL_PINS[i]);
    if (!filtInit) filt[i] = v;
    else filt[i] += (v - filt[i]) * FILTER;
  }
  filtInit = true;

  float mean = (filt[0] + filt[1] + filt[2]) / 3.0f;
  float vmax = max(filt[0], max(filt[1], filt[2]));
  float vmin = min(filt[0], min(filt[1], filt[2]));
  if (vmax - vmin < THRESH) return 0;

  for (int i = 0; i < 3; i++) {
    if (filt[i] > mean + HYST) bitState[i] = 1;
    else if (filt[i] < mean - HYST) bitState[i] = 0;
  }

  int sector = WHEEL_SECTOR[bitState[0] | (bitState[1] << 1) | (bitState[2] << 2)];
  if (sector < 0) return 0;

  int step = 0;
  if (lastSector >= 0 && sector != lastSector) {
    int diff = (sector - lastSector + 6) % 6;
    if (diff == 1) step = +1;
    else if (diff == 5) step = -1;
  }
  lastSector = sector;
  return step;
}

// ===== Scrollrad: Schritte -> Listeneintraege (eigener Task) =====
static volatile int wheelDelta = 0;
static portMUX_TYPE wheelMux = portMUX_INITIALIZER_UNLOCKED;

static void wheelTask(void *) {
  float acc = 0;
  int lastDir = 0;
  uint32_t lastStepMs = 0;
  float dtAvg = SLOW_DT;

  for (;;) {
    int s = readWheelStep();
    uint32_t now = millis();

    if (acc != 0 && now - lastStepMs > IDLE_MS) acc = 0;

    if (s != 0) {
      uint32_t dt = now - lastStepMs;
      if (dt > 200) dt = 200;
      lastStepMs = now;
      dtAvg = dtAvg * 0.6f + dt * 0.4f;

      // Richtungswechsel: Rest verwerfen, verhindert Zittern
      if (s != lastDir) {
        acc = 0;
        lastDir = s;
      }

      // Weicher Uebergang zwischen langsam und schnell
      float t = (SLOW_DT - dtAvg) / (SLOW_DT - FAST_DT);
      t = constrain(t, 0.0f, 1.0f);
      float stepsPerItem = STEPS_SLOW + (STEPS_FAST - STEPS_SLOW) * t;

      acc += s / stepsPerItem;

      int items = 0;
      while (acc >= 1.0f)  { items++; acc -= 1.0f; }
      while (acc <= -1.0f) { items--; acc += 1.0f; }

      if (items != 0) {
        portENTER_CRITICAL(&wheelMux);
        wheelDelta += items;
        portEXIT_CRITICAL(&wheelMux);
      }
    }
    vTaskDelay(1);
  }
}

int takeWheelDelta() {
  portENTER_CRITICAL(&wheelMux);
  int d = wheelDelta;
  wheelDelta = 0;
  portEXIT_CRITICAL(&wheelMux);
  return d;
}

void wheelBegin() {
  analogReadResolution(12);
  xTaskCreatePinnedToCore(wheelTask, "wheel", 4096, NULL, 2, NULL, 0);
}
