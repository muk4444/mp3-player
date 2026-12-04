#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

// ===== Display-Pins (ESP32-S3-LCD-1.47B) =====
#define LCD_MOSI 45
#define LCD_SCLK 40
#define LCD_CS   42
#define LCD_DC   41
#define LCD_RST  39
#define LCD_BL   46

Adafruit_ST7789 tft(&SPI, LCD_CS, LCD_DC, LCD_RST);
GFXcanvas16 *canvas = nullptr;
int W, H;

// ===== Farben (RGB565) =====
const uint16_t COL_BG      = 0x0000;  // schwarz
const uint16_t COL_HL      = 0x1AD9;  // blau
const uint16_t COL_TXT     = 0xAD55;  // grau
const uint16_t COL_TXT_SEL = 0xFFFF;  // weiss
const uint16_t COL_DIM     = 0x5ACB;  // dunkelgrau

// ===== Testliste =====
const char* ITEMS[] = {
  "Apfel", "Banane", "Kirsche", "Dattel", "Erdbeere",
  "Feige", "Grapefruit", "Holunder", "Ingwer", "Johannisbeere",
  "Kiwi", "Limette", "Mango", "Nektarine", "Orange",
  "Papaya", "Quitte", "Rhabarber", "Stachelbeere", "Traube"
};
const int N = sizeof(ITEMS) / sizeof(ITEMS[0]);
const int ROW_H = 34;

int selected = 0;
float scrollPos = 0;

// =====================================================
// ===== Scrollrad: Einstellungen zum Feinjustieren =====
// =====================================================
const int   WHEEL_PINS[3] = {4, 5, 6};
const int   THRESH  = 8;      // mV, Schwelle gegen Rauschen (vorher 10)
const int   HYST    = 4;      // mV, Hysterese pro Phase (vorher 5)
const float FILTER  = 0.3f;   // Glaettung 0..1 (kleiner = ruhiger)

const float STEPS_SLOW = 3.0f;  // Schritte pro Eintrag bei langsamem Drehen
const float STEPS_FAST = 2.0f;  // Schritte pro Eintrag bei schnellem Drehen
const float SLOW_DT    = 60.0f; // ms zwischen Schritten: ab hier "langsam"
const float FAST_DT    = 15.0f; // ms zwischen Schritten: ab hier "schnell"
const uint32_t IDLE_MS = 300;   // angefangenen Rest nach Pause verwerfen

// ===== Scrollrad: Erkennung der Motorschritte =====
const int8_t WHEEL_SECTOR[8] = {-1, 0, 2, 1, 4, 5, 3, -1};
float filt[3];
bool  filtInit = false;
int   bitState[3] = {0, 0, 0};
int   lastSector = -1;

int wheelReadAvg(int pin) {
  long s = 0;
  for (int i = 0; i < 8; i++) s += analogReadMilliVolts(pin);
  return s / 8;
}

// Liefert pro Motorschritt +1 oder -1, sonst 0
int readWheelStep() {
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
volatile int wheelDelta = 0;
portMUX_TYPE wheelMux = portMUX_INITIALIZER_UNLOCKED;

void wheelTask(void *) {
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

// ===== Zeichnen =====
void render() {
  canvas->fillScreen(COL_BG);
  int cy = H / 2;

  // Auswahlbalken fest in der Mitte
  canvas->fillRoundRect(8, cy - ROW_H / 2, W - 24, ROW_H, 8, COL_HL);

  canvas->setTextSize(2);
  for (int i = 0; i < N; i++) {
    float y = cy + (i - scrollPos) * ROW_H;
    if (y < -ROW_H || y > H + ROW_H) continue;
    canvas->setTextColor(i == selected ? COL_TXT_SEL : COL_TXT);
    canvas->setCursor(22, (int)y - 8);
    canvas->print(ITEMS[i]);
  }

  // Scrollleiste rechts
  int barH = max(14, H * 5 / N);
  int barY = (H - barH) * selected / (N - 1);
  canvas->fillRoundRect(W - 8, barY, 4, barH, 2, COL_DIM);

  tft.drawRGBBitmap(0, 0, canvas->getBuffer(), W, H);
}

void setup() {
  Serial.begin(115200);

  pinMode(LCD_BL, OUTPUT);
  digitalWrite(LCD_BL, HIGH);

  SPI.begin(LCD_SCLK, -1, LCD_MOSI, LCD_CS);
  tft.init(172, 320);
  tft.setSPISpeed(40000000);
  tft.setRotation(1);          // Querformat; 3 = um 180 Grad gedreht
  W = tft.width();
  H = tft.height();

  canvas = new GFXcanvas16(W, H);
  if (!canvas || !canvas->getBuffer()) {
    Serial.println("Kein Speicher fuer den Bildpuffer (PSRAM aktiv?)");
    while (true) delay(1000);
  }
  canvas->setTextWrap(false);

  analogReadResolution(12);
  xTaskCreatePinnedToCore(wheelTask, "wheel", 4096, NULL, 2, NULL, 0);

  render();
}

void loop() {
  int d = takeWheelDelta();
  if (d != 0) selected = constrain(selected + d, 0, N - 1);

  float diff = selected - scrollPos;
  if (fabs(diff) > 0.01f) {
    scrollPos += diff * 0.35f;          // weiches Nachgleiten
    if (fabs(selected - scrollPos) < 0.01f) scrollPos = selected;
    render();
  } else {
    delay(5);
  }
}
