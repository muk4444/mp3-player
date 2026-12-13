#pragma once
#include <Arduino.h>

void wheelBegin();        // startet den Rad-Task auf Kern 0
int  takeWheelDelta();    // Listenschritte seit dem letzten Aufruf (+ = weiter, - = zurueck)
