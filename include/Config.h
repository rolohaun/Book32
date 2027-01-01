#pragma once

#if defined(BOARD_LILYGO_T5S3_PRO)
#define SYSTEM_VERSION "1.6.0"
#define DEVICE_NAME "LILYGO T5 E-Paper S3 Pro Lite (H752-01)"
#define SLEEP_TIMEOUT_DEFAULT_MINUTES 10
#elif defined(BOARD_METALIO_EINK4_PLUS)
#define SYSTEM_VERSION "1.6.0"
#define DEVICE_NAME "Metalio E-INK4 Plus"
#define SLEEP_TIMEOUT_DEFAULT_MINUTES 10
#elif defined(BOARD_SEEED_STICKY)
#define SYSTEM_VERSION "1.6.0"
#define DEVICE_NAME "Seeed Studio Sticky"
#define SLEEP_TIMEOUT_DEFAULT_MINUTES 10
#else
#define SYSTEM_VERSION "1.6.0"
#define DEVICE_NAME "Book32"
#define SLEEP_TIMEOUT_DEFAULT_MINUTES 10
#endif

// Boards with a raw parallel panel driven by FastEPD (LilygoDisplay canvas UI,
// bezel/side keys, 16-gray images). Board-specific hardware stays behind each
// board's own macro.
#if defined(BOARD_LILYGO_T5S3_PRO) || defined(BOARD_METALIO_EINK4_PLUS)
#define BOOK32_PARALLEL_EPD 1
#else
#define BOOK32_PARALLEL_EPD 0
#endif

#if defined(BOARD_LILYGO_T5S3_PRO)
#define SLEEP_CONFIG_VERSION 3
#define SLEEP_MESSAGE_DEFAULT "Press BOOT to wake"
#elif defined(BOARD_METALIO_EINK4_PLUS)
// Sleep cuts the board's power; the power key cold-boots it.
#define SLEEP_CONFIG_VERSION 3
#define SLEEP_MESSAGE_DEFAULT "Press power to wake"
#elif defined(BOARD_SEEED_STICKY)
#define SLEEP_CONFIG_VERSION 2
#define SLEEP_MESSAGE_DEFAULT "Press power to wake"
#else
// Book32 v3: idle sleep became on-by-default (10 min); see loadSleepSettings().
#define SLEEP_CONFIG_VERSION 3
// The Book32 has one button and no power key.
#define SLEEP_MESSAGE_DEFAULT "Press button to wake"
#endif

// Offline management hotspot (SoftAP). When the device can't reach a known
// WiFi network, the main menu broadcasts this network so a phone can connect
// directly and reach the web interface at 192.168.4.1 (no router needed).
#define AP_SSID "InkDeck"

// Both supported panels are 800x480 natively and run the InkDeck UI in
// 480x800 portrait orientation.
#if defined(BOARD_LILYGO_T5S3_PRO)
#define SCREEN_WIDTH 524
#define SCREEN_HEIGHT 944
#elif defined(BOARD_METALIO_EINK4_PLUS)
#define SCREEN_WIDTH 668
#define SCREEN_HEIGHT 1200
#else
#define SCREEN_WIDTH 480
#define SCREEN_HEIGHT 800
#endif
#if defined(BOARD_LILYGO_T5S3_PRO)
#define PANEL_WIDTH 960
#define PANEL_HEIGHT 540
#elif defined(BOARD_METALIO_EINK4_PLUS)
#define PANEL_WIDTH 1216
#define PANEL_HEIGHT 684
#else
#define PANEL_WIDTH SCREEN_HEIGHT
#define PANEL_HEIGHT SCREEN_WIDTH
#endif
#define FONT_SIZE_DEFAULT 28
#define READER_FULL_REFRESH_INTERVAL_DEFAULT 15
#if defined(BOARD_METALIO_EINK4_PLUS)
#define READER_FONT_SIZE_DEFAULT 22  // ~297 ppi: 18 would read smaller than the LILYGO's
#elif defined(BOARD_SEEED_STICKY) || defined(BOARD_LILYGO_T5S3_PRO)
#define READER_FONT_SIZE_DEFAULT 18
#else
#define READER_FONT_SIZE_DEFAULT 9
#endif
#define READER_FONT_FAMILY_DEFAULT "openSans"

#if defined(BOARD_LILYGO_T5S3_PRO)
// H752-01 ONLY. The older H752 has a different display and power pinout.
#define PIN_BUTTON 0 // BOOT: back; hold 2s to sleep, release, then press to wake
#define PIN_FRONTLIGHT 11 // PT4103 enable: LOW off, HIGH on
#define FRONTLIGHT_BUTTON_I2C_ADDRESS 0x20 // PCA9535, S3 on IO1_2 (active low)
#define FRONTLIGHT_BUTTON_INPUT_REGISTER 1
#define FRONTLIGHT_BUTTON_MASK (1u << 2)
#define SD_CS 12
#define SD_MISO 21
#define SD_SCK 14
#define SD_MOSI 13
#define TOUCH_SDA 39
#define TOUCH_SCL 40
#define TOUCH_INT 3
#define TOUCH_RST 9
#define BOOK32_HAS_TOUCH 1
#define BOOK32_HAS_SD 1
#define BOOK32_HAS_BUZZER 0
#define OTA_FIRMWARE_ASSET "inkdeck-lilygo-firmware.bin"
#define OTA_FILESYSTEM_ASSET "inkdeck-lilygo-littlefs.bin"
#elif defined(BOARD_METALIO_EINK4_PLUS)
// Pockeink / Metalio E-INK4 Plus, ESP32-S31, board rev 1.3/1.4. Pins follow the
// vendor's config.h (CloudZao/Metalio-E-INK4-Plus) as used by CrossPoint.
// The panel, TPS65185 and expander wiring lives in FastEPD (BB_PANEL_METALIO_PLUS)
// and MetalioBoard.
#define PIN_BUTTON 61 // BOOT key: select/back; hold 2s to sleep
#define TOUCH_SDA 0   // shared I2C: expander, touch, PMIC, gauge, charger, RTC, IMU
#define TOUCH_SCL 1
#define TOUCH_INT 5   // FT6336U; reset is on expander P1.2
#define PIN_FRONTLIGHT_COOL 6
#define PIN_FRONTLIGHT_WARM 7
#define SD_MMC_CLK 24
#define SD_MMC_CMD 25
#define SD_MMC_D0 20
#define SD_MMC_D1 21
#define SD_MMC_D2 22
#define SD_MMC_D3 23
#define BOOK32_HAS_TOUCH 1
#define BOOK32_HAS_SD 1
#define BOOK32_HAS_BUZZER 0
// Gamepads use the Arduino core's BLE library (NimBLE backend): NimBLE-Arduino
// 1.4 has no ESP32-S31 support. See GamepadBleCore.cpp.
#ifndef BOOK32_HAS_GAMEPAD
#define BOOK32_HAS_GAMEPAD 1
#endif
#define OTA_FIRMWARE_ASSET "inkdeck-metalio-firmware.bin"
#define OTA_FILESYSTEM_ASSET "inkdeck-metalio-littlefs.bin"
#elif defined(BOARD_SEEED_STICKY)
// Seeed reTerminal E1002 / Sticky 3.97" (SSD1677)
#define PIN_BUTTON       4
#define PIN_BUTTON_UP    5
#define PIN_BUTTON_DOWN  6

#define EPD_SCK          13
#define EPD_MOSI         14
#define EPD_MISO         12
#define EPD_CS           15
#define EPD_DC           16
#define EPD_RST          17
#define EPD_BUSY         18
#define EPD_ENABLE       47

#define SD_CS            8
#define SD_MISO          12
#define SD_SCK           13
#define SD_MOSI          14
#define SD_POWER_ENABLE  10

#define TOUCH_SDA        3
#define TOUCH_SCL        2
#define TOUCH_INT        21
#define TOUCH_RST        41
#define TOUCH_ENABLE     42

#define PIN_BUZZER       48
#define PIN_MIC_ENABLE   38

#define PIN_POWER_HOLD    45
#define PIN_POWER_LOCK    46
#define PIN_CHARGE_ENABLE 39
#define PIN_CHARGE_STATUS 40
#define BATTERY_I2C_SDA   1
#define BATTERY_I2C_SCL   0

#define BOOK32_HAS_TOUCH 1
#define BOOK32_HAS_SD    1
#define BOOK32_HAS_BUZZER 1

#define OTA_FIRMWARE_ASSET "book32-sticky-firmware.bin"
#define OTA_FILESYSTEM_ASSET "book32-sticky-littlefs.bin"
#else
// Pin Definitions for Seeed XIAO ESP32-S3 (TRMNL 7.5" OG DIY Kit)
#define PIN_BAT_VOLT 1  
#define PIN_VBAT_SWITCH 6
#define VBAT_SWITCH_LEVEL HIGH
#define PIN_BUTTON   5  // "KEY3" button
#define PIN_BUTTON_PREV 2 // "KEY1": previous page
#define PIN_BUTTON_HOME 3 // "KEY2": InkDeck main menu

// Display Pins (TRMNL 7.5" OG DIY Kit)
#define EPD_SCK     7
#define EPD_MOSI    9
#define EPD_MISO    -1 
#define EPD_CS      44
#define EPD_DC      10
#define EPD_RST     38
#define EPD_BUSY    4

#define BOOK32_HAS_TOUCH 0
#define BOOK32_HAS_SD    0
#define BOOK32_HAS_BUZZER 0

#define OTA_FIRMWARE_ASSET "firmware.bin"
#define OTA_FILESYSTEM_ASSET "littlefs.bin"
#endif

// Bluetooth LE gamepads (NimBLE-Arduino; the core's BLE library on the
// Metalio). Boards without a supported BLE stack set 0.
#ifndef BOOK32_HAS_GAMEPAD
#define BOOK32_HAS_GAMEPAD 1
#endif

// Inkade (Game Boy / NES) runs on the touch boards.
#if defined(BOARD_LILYGO_T5S3_PRO) || defined(BOARD_SEEED_STICKY) || defined(BOARD_METALIO_EINK4_PLUS)
#define BOOK32_HAS_INKBOY 1
#else
#define BOOK32_HAS_INKBOY 0
#endif

// Music (MP3s and FLACs from the MicroSD card): the Metalio, which has a speaker and
// plays to Bluetooth earbuds.
#if defined(BOARD_METALIO_EINK4_PLUS)
#define BOOK32_HAS_MUSIC 1
#else
#define BOOK32_HAS_MUSIC 0
#endif

// Every finger held (InputMgr::heldTouches): game controls and pinch zoom.
#if BOOK32_HAS_INKBOY || defined(BOARD_METALIO_EINK4_PLUS)
#define BOOK32_HAS_MULTITOUCH 1
#else
#define BOOK32_HAS_MULTITOUCH 0
#endif

// Page books in the eReader (CBZ manga, and PDFs converted when uploaded),
// with pinch to zoom: the touch boards, which keep books on a MicroSD card.
#if BOOK32_HAS_TOUCH && BOOK32_HAS_SD
#define BOOK32_HAS_PAGE_BOOKS 1
#else
#define BOOK32_HAS_PAGE_BOOKS 0
#endif

// Live frames while a gesture moves a page (StickyDisplay / LilygoDisplay
// liveBegin, liveFrame, liveEnd).
#if BOOK32_HAS_PAGE_BOOKS && (defined(BOARD_SEEED_STICKY) || BOOK32_PARALLEL_EPD)
#define BOOK32_HAS_LIVE_VIEW 1
#else
#define BOOK32_HAS_LIVE_VIEW 0
#endif
// Boards whose Inkade video is the port of InkBoy's drive (320x288 window on
// an 800x480 panel).
#if defined(BOARD_SEEED_STICKY)
#define INKADE_INKBOY_VIDEO 1
#else
#define INKADE_INKBOY_VIDEO 0
#endif
// Boards whose Inkade frames can use FastEPD's fast video scan (FASTEPD::
// videoScan): the LILYGO, and the Metalio (experimental; serial transport).
// If the scan is unavailable or rejected, each new frame is a partial update
// of the game window instead.
#if defined(BOARD_LILYGO_T5S3_PRO) || defined(BOARD_METALIO_EINK4_PLUS)
#define INKADE_VIDEO_SCAN 1
#else
#define INKADE_VIDEO_SCAN 0
#endif

// The animated page turn ("Flip"): drawn by the ESP32-S31's 2D accelerator and shown
// with the video scan (PageFlip.cpp).
#if defined(BOARD_METALIO_EINK4_PLUS) && INKADE_VIDEO_SCAN
#define BOOK32_HAS_PAGE_FLIP 1
#else
#define BOOK32_HAS_PAGE_FLIP 0
#endif

// Idle power on the touch boards (Sticky, LILYGO, Metalio): every app, not only
// the reader, drops to 80 MHz 1.5 s after the last input (games excepted), and
// the main loop then rests 10 ms per pass instead of spinning.
#if BOOK32_HAS_TOUCH
#define BOOK32_IDLE_ALL_APPS 1
#else
#define BOOK32_IDLE_ALL_APPS 0
#endif

// CPU clock while busy (BatteryMgr idles the reader at 80 MHz). The S31 needs
// 320 MHz to keep the parallel panel's line data flowing while it draws.
#if defined(BOARD_METALIO_EINK4_PLUS)
#define CPU_FULL_SPEED_MHZ 320
#else
#define CPU_FULL_SPEED_MHZ 240
#endif

// System screens (main menu, Settings, keyboard) are laid out for 480 x 800.
// The Metalio's 668 x 1200 screen stretches them to its size, with fonts,
// icons and heights at BOOK32_UI_SCALE_PCT (see UiScale.h). Other boards keep
// the layout as drawn.
#if defined(BOARD_METALIO_EINK4_PLUS)
#define BOOK32_UI_WIDTH SCREEN_WIDTH
#define BOOK32_UI_HEIGHT SCREEN_HEIGHT
#define BOOK32_UI_SCALE_PCT 150
#else
#define BOOK32_UI_WIDTH 480
#define BOOK32_UI_HEIGHT 800
#define BOOK32_UI_SCALE_PCT 100
#endif

// Touch sounds through a speaker (Metalio: the Bluetooth audio chip's I2S
// input and an NS4150 amplifier) rather than a buzzer.
#if defined(BOARD_METALIO_EINK4_PLUS)
#define BOOK32_HAS_SPEAKER 1
#else
#define BOOK32_HAS_SPEAKER 0
#endif

// Boot diagnostics
// Set to 1 when debugging partition/filesystem issues. Keeping this off makes
// normal startup quieter and avoids walking the ebook filesystem every boot.
#define BOOK32_VERBOSE_BOOT_LOG 0

// Battery calibration
// Fully charged LiPo cells should read 4.20V. This board's ADC path reads a
// known-full pack around 3.91V with the raw divider math, so compensate here.
#define BATTERY_VOLTAGE_CALIBRATION 1.075f
#define BATTERY_EMPTY_VOLTAGE 3.00f
#define BATTERY_FULL_VOLTAGE 4.20f

// GitHub OTA Config
#define GITHUB_REPO "rolohaun/Book32"
#define GITHUB_USER "rolohaun"
