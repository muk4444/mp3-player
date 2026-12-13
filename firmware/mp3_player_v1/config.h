#pragma once
// ===== Pins und Einstellungen =====

// Display (ST7789 auf dem Board)
#define LCD_MOSI 45
#define LCD_SCLK 40
#define LCD_CS   42
#define LCD_DC   41
#define LCD_RST  39
#define LCD_BL   46

// microSD-Slot auf dem Board: fest verdrahtet, 4-Bit SDMMC
#define SD_CLK 14
#define SD_CMD 15
#define SD_D0  16
#define SD_D1  18
#define SD_D2  17
#define SD_D3  21

// DAC TLV320DAC3100
#define I2S_BCLK 7
#define I2S_LRC  8      // WS
#define I2S_DOUT 9      // DIN am DAC
#define I2C_SCL  10
#define I2C_SDA  11
#define DAC_RESET -1    // RST-Pin des DAC, -1 = nicht angeschlossen (Breakout hat Pull-up)

// Tasten (gegen GND geschaltet, interner Pull-up). Nicht angeschlossene Tasten stoeren nicht.
#define PIN_BOOT     0   // BOOT-Taste auf dem Board (von aussen bedienbar)
#define PIN_VOL_UP   2   // Lauter
#define PIN_VOL_DOWN 3   // Leiser
#define PIN_PLAY     12  // Play/Pause

// Scrollrad (Motorphasen U/V/W)
#define WHEEL_U 4
#define WHEEL_V 5
#define WHEEL_W 6

// Cover
#define THUMB     30    // kleines Cover in der Liste (Pixel)
#define BIG_COVER 136   // Cover in "Laeuft gerade"

// Systemordner auf der Karte (Index, Coverbilder, Hoerbuch-Positionen)
#define SYS_DIR "/.mp3player"
