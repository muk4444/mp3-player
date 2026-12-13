#pragma once
// ===== WLAN: Einrichtung ueber das Handy und Dateiverwaltung im Browser =====
// Beim ersten Start (noch kein Heimnetz gespeichert) oeffnet der Player das WLAN "MP3-Player".
// Wer sich damit verbindet, bekommt automatisch eine Anmeldeseite, auf der man das Heimnetz
// und sein Passwort eingibt. Danach verbindet sich der Player mit dem Heimnetz und ist im
// Browser unter http://mp3-player.local (oder seiner IP-Adresse) erreichbar.
//
// Der Webserver laeuft in einem eigenen Task. Alles, was die Bibliothek oder die Wiedergabe
// beruehrt (Loeschen, Umbenennen), fuehrt Netz::loop() im Hauptprogramm aus.
#include <Arduino.h>

namespace Netz {
  void begin();                 // in setup() nach lib.scan() und Player::begin()
  void loop();                  // regelmaessig aus loop() aufrufen

  bool enabled();               // WLAN eingeschaltet (Einstellung)
  void setEnabled(bool on);
  void startSetup();            // WLAN "MP3-Player" mit Anmeldeseite oeffnen
  bool inSetup();               // Einrichtung laeuft gerade
  bool configured();            // Heimnetz gespeichert

  String statusText();          // kurz fuer die Einstellungen, z.B. "192.168.1.23"
  String address();             // "http://192.168.1.23" oder leer

  // Ueber den Browser wurde etwas geaendert und seit ein paar Sekunden ist Ruhe:
  // Bibliothek neu einlesen, dann rescanDone() aufrufen.
  bool rescanDue();
  void rescanDone();

  bool takeMessage(String& out);   // Meldung fuer die Anzeige (z.B. "WLAN verbunden")
}
