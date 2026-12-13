// ===== Tasten =====
#include "buttons.h"
#include "config.h"

static const uint8_t PINS[BTN_COUNT] = {PIN_BOOT, PIN_VOL_UP, PIN_VOL_DOWN, PIN_PLAY};
static const uint32_t DEBOUNCE_MS = 25;
static const uint32_t LONG_MS = 600;
static const uint32_t REPEAT_MS = 120;
static const uint32_t MULTI_MS = 350;       // Pause zwischen Mehrfachklicks (nur Play/Pause)
static const uint32_t COMBO_LONG_MS = 1000;

struct Btn {
  bool down = false, raw = false;
  uint32_t changedAt = 0, downAt = 0, lastRepeat = 0;
  bool longFired = false, consumed = false;
  uint8_t clicks = 0;
  uint32_t clickDeadline = 0;
};
static Btn b[BTN_COUNT];
static uint8_t comboMask = 0;
static uint32_t comboAt = 0, comboRepeat = 0;
static bool comboLongFired = false;

static ButtonEvent queue[16];
static uint8_t qHead = 0, qTail = 0;

static void push(ButtonEventType t, uint8_t btn, uint8_t clicks = 0, uint8_t mask = 0) {
  uint8_t n = (qHead + 1) % 16;
  if (n == qTail) return;
  queue[qHead] = {t, btn, clicks, mask};
  qHead = n;
}

void buttonsBegin() {
  for (int i = 0; i < BTN_COUNT; i++) pinMode(PINS[i], INPUT_PULLUP);
}

static void scan() {
  uint32_t now = millis();
  for (int i = 0; i < BTN_COUNT; i++) {
    Btn& s = b[i];
    bool r = digitalRead(PINS[i]) == LOW;
    if (r != s.raw) { s.raw = r; s.changedAt = now; }
    if (r != s.down && now - s.changedAt >= DEBOUNCE_MS) {
      s.down = r;
      if (r) {
        s.downAt = now;
        s.longFired = false;
        s.consumed = false;
        // Ist schon eine andere Taste unten? -> Kombination
        for (int j = 0; j < BTN_COUNT; j++) {
          if (j != i && b[j].down && !b[j].longFired && !comboMask) {
            comboMask = MASK(i) | MASK(j);
            comboAt = now;
            comboRepeat = now;
            comboLongFired = false;
            s.consumed = b[j].consumed = true;
            b[j].clicks = 0;
            push(EV_COMBO, 0, 0, comboMask);
          }
        }
      } else {
        if (comboMask & MASK(i)) comboMask = 0;
        if (!s.consumed && !s.longFired) {
          if (i == BTN_PLAY) { s.clicks++; s.clickDeadline = now + MULTI_MS; }
          else push(EV_CLICK, i, 1);
        }
      }
    }
    // Mehrfachklick abgeschlossen?
    if (s.clicks && !s.down && now >= s.clickDeadline) {
      push(EV_CLICK, i, s.clicks > 3 ? 3 : s.clicks);
      s.clicks = 0;
    }
    if (s.down && !s.consumed) {
      if (!s.longFired && now - s.downAt >= LONG_MS) {
        s.longFired = true;
        s.lastRepeat = now;
        s.clicks = 0;
        push(EV_LONG, i);
      } else if (s.longFired && now - s.lastRepeat >= REPEAT_MS) {
        s.lastRepeat = now;
        push(EV_REPEAT, i);
      }
    }
  }
  if (comboMask) {
    if (now - comboAt >= 400 && now - comboRepeat >= 250) {
      comboRepeat = now;
      push(EV_COMBO_REPEAT, 0, 0, comboMask);
    }
    if (!comboLongFired && now - comboAt >= COMBO_LONG_MS) {
      comboLongFired = true;
      push(EV_COMBO_LONG, 0, 0, comboMask);
    }
  }
}

bool buttonsPoll(ButtonEvent& e) {
  scan();
  if (qHead == qTail) return false;
  e = queue[qTail];
  qTail = (qTail + 1) % 16;
  return true;
}
