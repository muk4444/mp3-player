#pragma once
// ===== Tasten: kurz, mehrfach, lang, halten und gemeinsam druecken =====
#include <Arduino.h>

enum ButtonId : uint8_t { BTN_BOOT, BTN_UP, BTN_DOWN, BTN_PLAY, BTN_COUNT };

enum ButtonEventType : uint8_t {
  EV_CLICK,         // kurz gedrueckt (bei Play/Pause: clicks = 1, 2 oder 3)
  EV_LONG,          // 0,6 s gehalten (einmal)
  EV_REPEAT,        // weiter gehalten: alle 120 ms
  EV_COMBO,         // zwei Tasten gemeinsam gedrueckt (mask)
  EV_COMBO_REPEAT,  // gemeinsam gehalten: alle 250 ms
  EV_COMBO_LONG     // gemeinsam 1 s gehalten (einmal)
};

struct ButtonEvent {
  ButtonEventType type;
  uint8_t btn;      // bei EV_CLICK/LONG/REPEAT
  uint8_t clicks;   // bei EV_CLICK
  uint8_t mask;     // bei Kombinationen: Bit je Taste (1 << BTN_...)
};

#define MASK(b) (1u << (b))

void buttonsBegin();
bool buttonsPoll(ButtonEvent& e);   // liefert true, solange Ereignisse anstehen
