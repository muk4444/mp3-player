# MP3 Player

Selbstbau-MP3-Player auf Basis des Waveshare ESP32-S3-LCD-1.47B.

## Hardware

- Board: Waveshare ESP32-S3-LCD-1.47B (ST7789, 172×320, Querformat)
- DAC: Adafruit TLV320DAC3100 (I2S, Kopfhörer- und Lautsprecherausgang)
- Scrollrad: Spindelmotor einer 2,5"-Festplatte (WD2500LPCX), als Generator ausgewertet
- 3 Drucktasten, LiPo-Akku

## Pinbelegung (geplant)

| Funktion | Pins |
|---|---|
| Scrollrad Phasen U/V/W | GP4, GP5, GP6 (ADC1), je über 10 kΩ |
| Scrollrad Common | Teiler 47 kΩ / 47 kΩ an 3V3/GND, 100 nF nach GND (~1,65 V) |
| Tasten | GP0, GP2, GP3 (gegen GND, interner Pull-up) |
| I2S zum DAC | GP7 = BCLK, GP8 = WS, GP9 = DIN |
| I2C zum DAC | GP10 = SCL, GP11 = SDA |
| Display (intern) | MOSI 45, SCLK 40, CS 42, DC 41, RST 39, BL 46 |

## Stand 2026-12-04: Scrollrad funktioniert

`firmware/scrollrad_liste/scrollrad_liste.ino` – getestete, gut funktionierende Version:

- Auswertung der drei Motorphasen über die 6 Sektoren (Vorzeichen gegen Mittelwert)
- Glättung (`FILTER = 0.3`), `THRESH = 8` mV, `HYST = 4` mV
- Sanfte Beschleunigung: 3 Schritte pro Eintrag langsam, 2 schnell (Übergang 60 → 15 ms)
- Richtungswechsel verwirft angefangenen Rest (kein Zittern)
- Rad läuft in eigenem FreeRTOS-Task auf Kern 0
- Testliste mit 20 Wörtern, weiches Nachgleiten, Auswahlbalken in der Mitte

Arduino IDE: Board „Waveshare ESP32-S3-LCD-1.47" bzw. „ESP32S3 Dev Module", esp32-Core 3.3.12,
USB CDC On Boot: Enabled, PSRAM: OPI. Bibliotheken: Adafruit ST7735 and ST7789 Library, Adafruit GFX.

## WLAN: Musik über den Browser hochladen

- **Erster Start:** Der Player öffnet das WLAN „MP3-Player“. Am Handy damit verbinden, die Anmeldeseite öffnet sich von selbst (sonst im Browser `192.168.4.1` aufrufen). Heimnetz wählen, Passwort eingeben, fertig. Nur 2,4-GHz-WLANs.
- **Danach:** Im Heimnetz im Browser `http://mp3-player.local` (oder die IP aus Einstellungen → WLAN) öffnen. Die Seite hat dieselben Bereiche wie der Player (Alben, Künstler, Playlisten, Favoriten, Hörbücher, Podcasts). Dateien oder ganze Ordner hineinziehen, Ordner anlegen, umbenennen, löschen, Titel anhören oder herunterladen.
- Nach Änderungen liest der Player die Bibliothek von selbst neu ein, sobald die Musik pausiert ist und das Rad 3 s nicht bedient wurde.
- Einstellungen → „WLAN“ schaltet WLAN an/aus, „WLAN einrichten“ öffnet die Einrichtung erneut (z. B. neuer Router).
- Code: `netz.cpp`/`netz.h` (WLAN, Webserver), `webseite.h` (Webseiten).
