#include "BatteryMgr.h"
#include "GamepadMgr.h"
#include "SleepDefaults.h"
#include "../../include/Config.h"
#include "Config.h"
#include <esp_sleep.h>
#include "Book32FS.h"
#include "DisplayMgr.h"
#include "InputMgr.h"
#include "AppMgr.h"
#include "RomStorage.h"
#include "../Book32_Web/WebMgr.h"
#include <ArduinoJson.h>
#include <Fonts/FreeSans18pt7b.h>
#include <esp32-hal-cpu.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#if BOOK32_PARALLEL_EPD
#include <Wire.h>
#include <SPI.h>
#include "MetalioBoard.h"
// BQ27220 fuel gauge at 0x55 on the shared Wire bus (LILYGO and Metalio).
static bool lilygoGaugeWord(uint8_t reg, uint16_t& value) {
    MetalioBusLock lock;  // the Metalio's touch task reads on this bus too
    Wire.beginTransmission(0x55);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(0x55, 2) != 2) return false;
    value = Wire.read();
    value |= Wire.read() << 8;
    return true;
}
#endif
#if defined(BOARD_SEEED_STICKY)
#include <Wire.h>
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "MetalioBoard.h"
#endif

// Static constants
const float BatteryMgr::CHARGE_THRESHOLD = 0.03f;  // 30mV increase = charging (avoid false positives from fluctuation)
const float BatteryMgr::CRITICAL_VOLTAGE = 3.0f;   // Shutdown at 3.0V
const float BatteryMgr::HIGH_VOLTAGE_THRESHOLD = 4.0f;  // Assume charging if voltage >= this
const float BatteryMgr::SPIKE_REJECT_THRESHOLD = 0.5f;  // Reject readings that jump > 0.5V

static int voltageToPercentage(float voltage) {
    if (voltage >= BATTERY_FULL_VOLTAGE) return 100;
    if (voltage <= BATTERY_EMPTY_VOLTAGE) return 0;

    return (int)(((voltage - BATTERY_EMPTY_VOLTAGE) /
                 (BATTERY_FULL_VOLTAGE - BATTERY_EMPTY_VOLTAGE)) * 100.0f + 0.5f);
}

// Drive a pin to a fixed level and keep it there through deep sleep.
static void holdSleepPin(int pin, uint8_t level) {
    const gpio_num_t gpio = static_cast<gpio_num_t>(pin);
    gpio_hold_dis(gpio);
    pinMode(pin, OUTPUT);
    digitalWrite(pin, level);
    gpio_hold_en(gpio);
}

#if defined(BOARD_LILYGO_T5S3_PRO)
// LILYGO's own deep sleep puts the SX1262 LoRa radio to sleep: out of reset it
// idles in standby (about 0.6 mA) for as long as the battery lasts. Boards
// without the radio just see an ignored SPI write.
static void sleepLoraRadio() {
    constexpr int LORA_CS = 46, LORA_BUSY = 47;
    pinMode(LORA_BUSY, INPUT);
    for (int i = 0; i < 20 && digitalRead(LORA_BUSY) == HIGH; ++i) delay(1);
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(LORA_CS, LOW);
    SPI.transfer(0x84);  // SetSleep, cold start: the radio needs no state
    SPI.transfer(0x00);
    digitalWrite(LORA_CS, HIGH);
    SPI.endTransaction();
    delay(2);
}

// The BQ25896 charger: leave its ADC in one-shot mode (REG02 bit 6) so it
// does not convert every second while the board sleeps.
static void stopChargerAdc() {
    MetalioBusLock lock;
    Wire.beginTransmission(0x6B);
    Wire.write(0x02);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(0x6B, 1) != 1) return;
    const uint8_t reg = Wire.read();
    if (!(reg & 0xC0)) return;
    Wire.beginTransmission(0x6B);
    Wire.write(0x02);
    Wire.write(reg & ~0xC0);
    Wire.endTransmission();
}
#endif

#if defined(BOARD_SEEED_STICKY)
static bool readGaugeWord(uint8_t reg, uint16_t& value) {
    constexpr uint8_t GAUGE_ADDRESS = 0x55;
    Wire1.beginTransmission(GAUGE_ADDRESS);
    Wire1.write(reg);
    if (Wire1.endTransmission(false) != 0) return false;
    if (Wire1.requestFrom(GAUGE_ADDRESS, static_cast<uint8_t>(2), static_cast<uint8_t>(true)) != 2) return false;
    uint8_t low = Wire1.read();
    uint8_t high = Wire1.read();
    value = static_cast<uint16_t>(low) | (static_cast<uint16_t>(high) << 8);
    return true;
}
#endif

BatteryMgr::BatteryMgr() : _lastReadTime(0), _historyIndex(0), _lastHistoryUpdate(0),
                           _previousVoltage(0.0f), _lastValidVoltage(0.0f),
                           _criticalCount(0), _lastChargingTime(0),
                           _sleepTimeoutMinutes(SLEEP_TIMEOUT_DEFAULT_MINUTES),
                           _sleepMessage(SLEEP_MESSAGE_DEFAULT), _lastActivityTime(0),
                           _readerActive(false), _cpuReduced(false), _sleeping(false),
                           _lastDisplayedCharging(false), _lastIndicatorUpdate(0) {
    _cachedStatus = {0.0f, 0, false};
    // Initialize history
    for (int i = 0; i < 5; i++) {
        _voltageHistory[i] = 0.0f;
        _historyTimes[i] = 0;
    }
}

BatteryMgr& BatteryMgr::getInstance() {
    static BatteryMgr instance;
    return instance;
}

void BatteryMgr::init() {
#if BOOK32_PARALLEL_EPD
    _cachedStatus = {3.7f, 50, false};
#elif defined(BOARD_SEEED_STICKY)
    pinMode(PIN_CHARGE_STATUS, INPUT_PULLUP);
    Wire1.begin(BATTERY_I2C_SDA, BATTERY_I2C_SCL, 400000);
    Wire1.setTimeOut(10);
    _cachedStatus = {3.7f, 50, digitalRead(PIN_CHARGE_STATUS) == LOW};
#else
    pinMode(PIN_BAT_VOLT, INPUT);
#ifdef PIN_VBAT_SWITCH
    pinMode(PIN_VBAT_SWITCH, OUTPUT);
    digitalWrite(PIN_VBAT_SWITCH, !VBAT_SWITCH_LEVEL); // Keep it off
#endif
    // ADC calibration/attentuation might be needed for S3
    analogSetAttenuation(ADC_11db);
#endif

    // Perform initial read to populate cache
    updateCache();

    // Initialize voltage history and previous voltage with current reading
    _previousVoltage = _cachedStatus.voltage;
    for (int i = 0; i < 5; i++) {
        _voltageHistory[i] = _cachedStatus.voltage;
        _historyTimes[i] = millis();
    }
    _lastHistoryUpdate = millis();

    Serial.printf("Battery: Initial voltage %.2fV (%d%%)\n", _cachedStatus.voltage, _cachedStatus.percentage);

    // Load sleep settings from EbookFS
    loadSleepSettings();

    // Initialize activity timer
    _lastActivityTime = millis();
}

void BatteryMgr::update() {
    unsigned long now = millis();

    if (_fullSpeedHolds.load() > 0) {
        if (_cpuReduced) {
            setCpuFrequencyMhz(CPU_FULL_SPEED_MHZ);
            _cpuReduced = false;
            Serial.println("CPU back to full speed for network work");
        }
    } else {
#if BOOK32_IDLE_ALL_APPS
        App* app = AppMgr::getInstance().getCurrentApp();
        const bool idleAllowed = app && app->allowsIdleCpu();
#else
        const bool idleAllowed = _readerActive;
#endif
        if (!idleAllowed && _cpuReduced) {
            setCpuFrequencyMhz(CPU_FULL_SPEED_MHZ);
            _cpuReduced = false;
        } else if (idleAllowed && !_cpuReduced && now - _lastActivityTime >= 1500) {
            if (setCpuFrequencyMhz(80)) {
                _cpuReduced = true;
                Serial.println("CPU idling at 80 MHz");
            }
        }
    }

    // Update voltage history periodically for trend analysis on the XIAO
    // hardware. Sticky reports charge state directly through its gauge/charger.
#if !BOOK32_HAS_TOUCH
    if (now - _lastHistoryUpdate >= HISTORY_INTERVAL_MS) {
        // Make sure cache is fresh
        if (now - _lastReadTime >= CACHE_DURATION_MS) {
            updateCache();
        }

        // Add current voltage to history
        _voltageHistory[_historyIndex] = _cachedStatus.voltage;
        _historyTimes[_historyIndex] = now;
        _historyIndex = (_historyIndex + 1) % 5;
        _lastHistoryUpdate = now;

        // Check if voltage is trending upward (charging)
        // Compare oldest reading to current
        int oldestIndex = _historyIndex;  // After increment, this points to oldest
        float oldestVoltage = _voltageHistory[oldestIndex];
        unsigned long oldestTime = _historyTimes[oldestIndex];

        // Compare with oldest reading (at least 90 seconds old for slow charging detection)
        if (oldestTime > 0 && (now - oldestTime) >= 90000) {
            float voltageChange = _cachedStatus.voltage - oldestVoltage;

            // If voltage increased by more than threshold, we're charging
            if (voltageChange > CHARGE_THRESHOLD) {
                if (!_cachedStatus.charging) {
                    _cachedStatus.charging = true;
                    Serial.printf("Battery: Charging detected via trend (%.3fV -> %.3fV, +%.3fV)\n",
                                 oldestVoltage, _cachedStatus.voltage, voltageChange);
                }
                _lastChargingTime = now;  // Track when charging was last seen
            } else if (_cachedStatus.voltage < HIGH_VOLTAGE_THRESHOLD && voltageChange < -CHARGE_THRESHOLD) {
                // Voltage is dropping and below high threshold = not charging
                if (_cachedStatus.charging) {
                    _cachedStatus.charging = false;
                    Serial.printf("Battery: Discharging detected (%.3fV -> %.3fV, %.3fV)\n",
                                 oldestVoltage, _cachedStatus.voltage, voltageChange);
                }
            }
        }
    }
#else
    if (now - _lastReadTime >= CACHE_DURATION_MS) updateCache();
#endif

    // Check for critical low battery
    if (isCriticallyLow()) {
        Serial.println("CRITICAL: Battery voltage too low! Shutting down...");
        shutdownLowBattery();
    }

    // Check for idle timeout (only if enabled and not charging)
    if (_sleepTimeoutMinutes > 0 && !_cachedStatus.charging && !_idleSuspended) {
        // Signed: activity is also recorded from other tasks (web uploads on
        // the other core). One stamped just after `now` was read must count as
        // "no idle time", not wrap to ~49 days and trigger sleep at once.
        const long idleTime = long(now - _lastActivityTime);
        const long timeoutMs = long(_sleepTimeoutMinutes) * 60 * 1000;
        if (idleTime >= timeoutMs) {
            Serial.printf("Idle timeout reached (%d minutes). Entering sleep...\n", _sleepTimeoutMinutes);
            enterIdleSleep();
        }
    }
}

void BatteryMgr::updateCache(bool clearStaleCharging) {
#if BOOK32_PARALLEL_EPD
    uint16_t mv = 0, soc = 0, current = 0;
    if (lilygoGaugeWord(0x08, mv) && mv >= 2500 && mv <= 5000) {
        const int percent = lilygoGaugeWord(0x2C, soc) ? constrain((int)soc, 0, 100) : voltageToPercentage(mv / 1000.f);
        const bool charging = lilygoGaugeWord(0x0C, current) && (int16_t)current > 0;
        _cachedStatus = {mv / 1000.f, percent, charging};
        if (charging) _lastChargingTime = millis();
    }
    _lastReadTime = millis();
    return;
#elif defined(BOARD_SEEED_STICKY)
    (void)clearStaleCharging;
    uint16_t millivolts = 0;
    uint16_t stateOfCharge = 0;
    uint16_t rawCurrent = 0;
    bool voltageOK = readGaugeWord(0x08, millivolts);
    bool socOK = readGaugeWord(0x2C, stateOfCharge);
    bool currentOK = readGaugeWord(0x0C, rawCurrent);

    if (voltageOK && millivolts >= 2500 && millivolts <= 5000) {
        float voltage = millivolts / 1000.0f;
        int percentage = socOK ? constrain(static_cast<int>(stateOfCharge), 0, 100)
                               : voltageToPercentage(voltage);
        int16_t current = currentOK ? static_cast<int16_t>(rawCurrent) : 0;
        bool charging = digitalRead(PIN_CHARGE_STATUS) == LOW || current > 0;
        _cachedStatus = {voltage, percentage, charging};
        _lastValidVoltage = voltage;
        _previousVoltage = voltage;
        if (charging) _lastChargingTime = millis();
    } else {
        // Keep the last plausible value through a transient I2C failure. This
        // also prevents a missing gauge from triggering an immediate shutdown.
        _cachedStatus.charging = digitalRead(PIN_CHARGE_STATUS) == LOW;
        Serial.println("Battery: BQ27220 read failed; retaining cached status");
    }
    _lastReadTime = millis();
    return;
#else
#ifdef PIN_VBAT_SWITCH
    digitalWrite(PIN_VBAT_SWITCH, VBAT_SWITCH_LEVEL); // Turn on measurement
    delay(5); // Wait for stabilization
#endif

    // Read ADC - average 30 samples for stability
    uint32_t raw = 0;
    for(int i = 0; i < 30; i++) {
        raw += analogRead(PIN_BAT_VOLT);
        delay(1);
    }
    raw /= 30;

#ifdef PIN_VBAT_SWITCH
    digitalWrite(PIN_VBAT_SWITCH, !VBAT_SWITCH_LEVEL); // Turn off to save power
#endif

    // Convert to battery voltage through the 2:1 divider, then apply the board
    // calibration factor from Config.h.
    float voltage = (raw / 4095.0f) * 3.3f * 2.0f;
    voltage *= BATTERY_VOLTAGE_CALIBRATION;
    if (voltage > BATTERY_FULL_VOLTAGE) {
        voltage = BATTERY_FULL_VOLTAGE;
    }

    // Spike rejection: discard readings that jump too far from last valid reading
    // This protects against ADC noise during heavy WiFi activity
    if (_lastValidVoltage > 0.0f && fabsf(voltage - _lastValidVoltage) > SPIKE_REJECT_THRESHOLD) {
        Serial.printf("Battery: SPIKE REJECTED (%.3fV -> %.3fV, delta=%.3fV) - keeping %.3fV\n",
                     _lastValidVoltage, voltage, voltage - _lastValidVoltage, _lastValidVoltage);
        voltage = _lastValidVoltage;  // Keep previous valid reading
    } else {
        _lastValidVoltage = voltage;  // Accept as valid
    }

    // Calculate percentage (LiPo: 3.0V = 0%, 4.2V = 100%)
    int percentage = voltageToPercentage(voltage);

    // Charging is decided only by the 90s trend analysis in update(). The ADC
    // wobbles by more than 20mV between single reads, so read-to-read
    // detection flipped the state (and repainted the panel) constantly. An
    // explicit UI refresh drops the label only once no rise has been seen for
    // a few minutes.
    bool currentCharging = _cachedStatus.charging;
    if (clearStaleCharging && currentCharging &&
        millis() - _lastChargingTime >= STALE_CHARGING_MS) {
        currentCharging = false;
    }

    // High voltage means "full", not necessarily connected to the charger. We
    // only label it charging when voltage is actually rising.

    // Update previous voltage for next comparison
    _previousVoltage = voltage;

    // Update cache
    _cachedStatus = {voltage, percentage, currentCharging};
    _lastReadTime = millis();
#endif
}

bool BatteryMgr::isCriticallyLow() {
    // Make sure we have a fresh reading
    if (millis() - _lastReadTime >= CACHE_DURATION_MS) {
        updateCache();
    }

    // Charging grace period: if charging was detected recently, don't allow critical shutdown
    // WiFi noise can simultaneously corrupt voltage AND flip charging state
    if (_lastChargingTime > 0 && (millis() - _lastChargingTime) < CHARGING_GRACE_MS) {
        _criticalCount = 0;
        return false;
    }

    // Require consecutive critical readings to prevent single-spike shutdown
    if (_cachedStatus.voltage <= CRITICAL_VOLTAGE && !_cachedStatus.charging) {
        _criticalCount++;
        Serial.printf("Battery: Critical reading #%d (%.2fV)\n", _criticalCount, _cachedStatus.voltage);
        if (_criticalCount >= CRITICAL_CONFIRM_COUNT) {
            return true;  // Confirmed critically low
        }
    } else {
        if (_criticalCount > 0) {
            Serial.printf("Battery: Critical counter reset (voltage=%.2fV, charging=%s)\n",
                         _cachedStatus.voltage, _cachedStatus.charging ? "yes" : "no");
        }
        _criticalCount = 0;  // Reset counter on any normal reading
    }
    return false;
}

void BatteryMgr::shutdownLowBattery() {
    Serial.println("Battery critically low - entering deep sleep");
    Serial.printf("Voltage: %.2fV\n", _cachedStatus.voltage);
    Serial.flush();
    _sleepMessage = "Battery low - connect USB to charge";
    _lowBatterySleep = true;  // never hide this warning behind a book cover
    enterIdleSleep();
}

BatteryStatus BatteryMgr::getStatus() {
    // Refresh cache if expired
    if (millis() - _lastReadTime >= CACHE_DURATION_MS) {
        updateCache();
    }
    return _cachedStatus;
}

BatteryStatus BatteryMgr::refreshNow() {
    updateCache(true);
    return _cachedStatus;
}

float BatteryMgr::getVoltage() {
    return getStatus().voltage;
}

int BatteryMgr::getPercentage() {
    return getStatus().percentage;
}

bool BatteryMgr::isCharging() {
    return getStatus().charging;
}

void BatteryMgr::loadSleepSettings() {
    _sleepTimeoutMinutes = SLEEP_TIMEOUT_DEFAULT_MINUTES;
    _sleepMessage = SLEEP_MESSAGE_DEFAULT;
    _sleepScreen = SleepScreen::COVER_AND_MESSAGE;
    bool saveMigratedSettings = false;

    // Load from EbookFS partition. Sticky versions before 1.2.13 wrote an
    // implicit disabled value (0), even though sleep was not yet functional.
    // Migrate that legacy value once so existing devices receive the new
    // 10-minute default; an explicit Off choice saved by this version remains
    // off because it carries the current schema version.
    if (EbookFS.exists("/sleep_config.json")) {
        File file = EbookFS.open("/sleep_config.json", "r");
        if (file) {
            DynamicJsonDocument doc(512);
            if (!deserializeJson(doc, file)) {
                int configVersion = doc["configVersion"] | 1;
                _sleepTimeoutMinutes = doc["sleepTimeout"] | SLEEP_TIMEOUT_DEFAULT_MINUTES;
                _sleepMessage = doc["sleepMessage"] | SLEEP_MESSAGE_DEFAULT;
                const bool messageMigrated = sleepMessageNeedsMigration(configVersion, _sleepMessage.c_str());
                if (messageMigrated) _sleepMessage = SLEEP_MESSAGE_DEFAULT;
                _sleepScreen = sleepScreenFromName(doc["sleepScreen"] | "cover");
#if !defined(BOARD_LILYGO_T5S3_PRO)
                // Sticky (v2) and Book32 (v3) once stored an implicit 0 because
                // idle sleep was off by default; give them the 10-minute default
                // once. An explicit Off saved at the current version stays off.
                if (configVersion < SLEEP_CONFIG_VERSION && _sleepTimeoutMinutes == 0) {
                    _sleepTimeoutMinutes = SLEEP_TIMEOUT_DEFAULT_MINUTES;
                }
#endif
                saveMigratedSettings = configVersion < SLEEP_CONFIG_VERSION || messageMigrated;
            }
            file.close();
        }
    } else {
        saveMigratedSettings = true;
    }

    _sleepTimeoutMinutes = constrain(_sleepTimeoutMinutes, 0, 60);
    // An empty message is a choice: the sleep screen is left blank (or shows
    // the cover alone). Only a missing setting falls back to the default.

    if (saveMigratedSettings) {
        DynamicJsonDocument doc(512);
        doc["configVersion"] = SLEEP_CONFIG_VERSION;
        doc["sleepTimeout"] = _sleepTimeoutMinutes;
        doc["sleepMessage"] = _sleepMessage;
        doc["sleepScreen"] = sleepScreenName(_sleepScreen);
        File file = EbookFS.open("/sleep_config.json", FILE_WRITE);
        if (file) {
            serializeJson(doc, file);
            file.close();
        }
    }

    Serial.printf("Loaded sleep settings: timeout=%d min, message=%s\n",
                  _sleepTimeoutMinutes, _sleepMessage.c_str());
    resetIdleTimer();
}

void BatteryMgr::resetIdleTimer() {
    _lastActivityTime = millis();
    if (_cpuReduced) {
        setCpuFrequencyMhz(CPU_FULL_SPEED_MHZ);
        _cpuReduced = false;
    }
}

void BatteryMgr::holdFullSpeed() {
    _fullSpeedHolds.fetch_add(1);
    // On the main loop itself, raise the clock now; from any other task, let
    // the main loop do it on its next pass (BatteryMgr::update).
    if (strcmp(pcTaskGetName(nullptr), "loopTask") == 0) {
        if (_cpuReduced) {
            setCpuFrequencyMhz(CPU_FULL_SPEED_MHZ);
            _cpuReduced = false;
        }
        return;
    }
    for (int i = 0; i < 100 && _cpuReduced; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void BatteryMgr::releaseFullSpeed() {
    if (_fullSpeedHolds.fetch_sub(1) == 1) {
        _lastActivityTime = millis();  // Idle again only 1.5 s after the work
    }
}

void BatteryMgr::setReaderActive(bool active) {
    if (!active && _cpuReduced) {
        setCpuFrequencyMhz(CPU_FULL_SPEED_MHZ);
        _cpuReduced = false;
    }
    _readerActive = active;
    _lastActivityTime = millis();
}

void BatteryMgr::enterIdleSleep() {
#if BOOK32_HAS_INKBOY
    // Never sleep (and shut the network down) under a ROM upload.
    if (RomStorage::uploading()) { resetIdleTimer(); return; }
#endif
    if (_sleeping) return;
    _sleeping = true;
    Serial.println("Entering idle sleep...");
    Serial.printf("Sleep message: %s\n", _sleepMessage.c_str());
    Serial.flush();

    // Stop the active app first so background scans are cancelled and state is
    // flushed. Then stop input polling and all network services before rails
    // are removed.
    App* currentApp = AppMgr::getInstance().getCurrentApp();
    if (currentApp) currentApp->stopForSleep();
    InputMgr::getInstance().prepareForSleep();
    GamepadMgr::getInstance().shutdown();
    WebMgr::getInstance().stop();
    // Every board (including Book32's management hotspot) powers the radio
    // fully down before sleeping.
    WiFi.setAutoReconnect(false);
    WiFi.softAPdisconnect(true);
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);

    // Sleep screen: the cover of the book being read with the message under
    // it (default), the cover alone, or the message alone. Low battery always
    // shows its warning.
    Book32Display& display = DisplayMgr::getInstance().getDisplay();
    const bool drewCover = _sleepScreen != SleepScreen::MESSAGE_ONLY && !_lowBatterySleep && _coverRenderer &&
                           _coverRenderer(_sleepScreen == SleepScreen::COVER_ONLY ? String() : _sleepMessage);
    Serial.printf("Sleep screen: %s\n", drewCover ? "book cover" : "message");
    if (!drewCover) {
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        if (_sleepMessage.length()) {  // empty message: a blank screen
        display.setFont(&FreeSans18pt7b);
        display.setTextColor(GxEPD_BLACK);

        // Calculate text bounds for centering
        int16_t tbx, tby;
        uint16_t tbw, tbh;
        display.getTextBounds(_sleepMessage.c_str(), 0, 0, &tbx, &tby, &tbw, &tbh);

        // Center the text on screen
        int16_t x = (display.width() - tbw) / 2 - tbx;
        int16_t y = (display.height() - tbh) / 2 - tby;

        display.setCursor(x, y);
        display.print(_sleepMessage);
        }
    } while (display.nextPage());
    }

    // Wait for display to finish updating.
    delay(100);

#if defined(BOARD_LILYGO_T5S3_PRO)
    display.hibernate();
    sleepLoraRadio();
    stopChargerAdc();
    endEbookStorageForSleep();
    pinMode(PIN_BUTTON, INPUT_PULLUP);
    while (digitalRead(PIN_BUTTON) == LOW) delay(20);
    esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BUTTON, 0);
    // Without holds these float in deep sleep: the GT911 would leave reset
    // and scan for touches all night, and the SD card and radio would see
    // their chip selects drift. LILYGO holds both resets low too.
    holdSleepPin(TOUCH_RST, LOW);
    holdSleepPin(1, LOW);   // LoRa reset
    holdSleepPin(46, HIGH); // LoRa chip select
    holdSleepPin(SD_CS, HIGH);
    gpio_deep_sleep_hold_en();
#elif defined(BOARD_METALIO_EINK4_PLUS)
    display.hibernate();
    endEbookStorageForSleep();
    // Wait for the key that asked for sleep (BOOT or power) to be released:
    // the switch chip would take a held power key as a request to turn on.
    pinMode(PIN_BUTTON, INPUT_PULLUP);
    while (digitalRead(PIN_BUTTON) == LOW || MetalioBoard::heldKeys()) delay(20);
    delay(50);
    Serial.println("Metalio: cutting power (press power to start again)");
    Serial.flush();
    MetalioBoard::powerOff();
    // Still powered: the switch did not respond. Deep sleep until a key pulls
    // the expander's open-drain INT line low; reading the inputs releases it.
    Serial.println("Metalio: power stayed on; deep sleep until a key is pressed");
    {
        uint16_t inputs;
        MetalioBoard::readInputs(inputs);
    }
    esp_sleep_enable_ext1_wakeup(1ULL << MetalioBoard::EXPANDER_INT_GPIO, ESP_EXT1_WAKEUP_ANY_LOW);
#elif defined(BOARD_SEEED_STICKY)
    display.hibernate();
    endEbookStorageForSleep();

    // GPIO4 is active low. Do not arm it until the press which requested sleep
    // has been released, otherwise it wakes the ESP32-S3 immediately.
    pinMode(PIN_BUTTON, INPUT_PULLUP);
    while (digitalRead(PIN_BUTTON) == LOW) delay(50);
    delay(50);
    esp_sleep_enable_ext1_wakeup(1ULL << PIN_BUTTON, ESP_EXT1_WAKEUP_ANY_LOW);

    // Match Seeed/FreeInk's rail shutdown: prevent back-powering through reset,
    // gate every switched peripheral, and keep the charger enabled in sleep.
    holdSleepPin(EPD_RST, LOW);
    holdSleepPin(EPD_ENABLE, LOW);
    holdSleepPin(TOUCH_RST, LOW);
    holdSleepPin(TOUCH_ENABLE, LOW);
    holdSleepPin(SD_POWER_ENABLE, LOW);
    holdSleepPin(PIN_MIC_ENABLE, LOW);
    holdSleepPin(PIN_BUZZER, LOW);
    holdSleepPin(PIN_CHARGE_ENABLE, LOW);

    esp_sleep_config_gpio_isolate();
    gpio_deep_sleep_hold_en();
#else
    // Book32: the same care as the touch boards. Put the panel controller into
    // its own deep sleep, arm the wake button only after the press that may
    // have requested sleep is released, and hold the outputs at fixed levels
    // so the battery divider stays off and the controller is not glitched
    // awake while the ESP32-S3 sleeps.
    display.hibernate();
    pinMode(PIN_BUTTON, INPUT_PULLUP);
    while (digitalRead(PIN_BUTTON) == LOW) delay(50);
    delay(50);
#ifdef PIN_VBAT_SWITCH
    holdSleepPin(PIN_VBAT_SWITCH, !VBAT_SWITCH_LEVEL);
#endif
    holdSleepPin(EPD_CS, HIGH);
    holdSleepPin(EPD_RST, HIGH);
    gpio_deep_sleep_hold_en();
    esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BUTTON, 0);
    rtc_gpio_pullup_en((gpio_num_t)PIN_BUTTON);
    rtc_gpio_pulldown_dis((gpio_num_t)PIN_BUTTON);
#endif

    // Enter deep sleep
    Serial.println("Going to deep sleep...");
    Serial.flush();
    delay(50);
    esp_deep_sleep_start();
}

void BatteryMgr::drawStatusIndicator() {
    // Only update if charging state actually changed
    bool currentCharging = _cachedStatus.charging;

#if BOOK32_HAS_TOUCH
    // Sticky uses a single full-frame canvas. Its active app redraws the
    // battery as part of the complete composited frame; drawing only this
    // indicator would replace the rest of that canvas with white before the
    // forced-differential partial refresh.
    _lastDisplayedCharging = currentCharging;
    return;
#endif

    // Only refresh display when charging state changes (plugged in or unplugged)
    if (currentCharging == _lastDisplayedCharging) {
        return;  // No change, no update needed
    }

    // Get display reference
    Book32Display& display = DisplayMgr::getInstance().getDisplay();

    // Indicator position (top-right corner)
    // Small 50x25 area for a battery icon with charging indicator
    const int INDICATOR_WIDTH = 55;
    const int INDICATOR_HEIGHT = 30;
    const int INDICATOR_X = display.width() - INDICATOR_WIDTH - 5;
    const int INDICATOR_Y = 5;

    // Use partial window for just the indicator area
    display.setPartialWindow(INDICATOR_X, INDICATOR_Y, INDICATOR_WIDTH, INDICATOR_HEIGHT);

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);

        // Battery outline
        int batX = INDICATOR_X + 5;
        int batY = INDICATOR_Y + 5;
        int batW = 40;
        int batH = 20;

        display.drawRect(batX, batY, batW, batH, GxEPD_BLACK);
        display.fillRect(batX + batW, batY + 5, 3, 10, GxEPD_BLACK);  // Battery tip

        // Battery fill based on percentage
        int fillWidth = (_cachedStatus.percentage * (batW - 4)) / 100;
        if (fillWidth > 0) {
            display.fillRect(batX + 2, batY + 2, fillWidth, batH - 4, GxEPD_BLACK);
        }

        // Draw lightning bolt if charging
        if (currentCharging) {
            // Draw white lightning bolt on the black fill
            int boltX = batX + batW / 2;
            int boltY = batY + 2;
            // Simple lightning bolt shape
            display.drawLine(boltX, boltY, boltX - 4, batY + batH/2, GxEPD_WHITE);
            display.drawLine(boltX - 4, batY + batH/2, boltX + 2, batY + batH/2, GxEPD_WHITE);
            display.drawLine(boltX + 2, batY + batH/2, boltX - 2, batY + batH - 2, GxEPD_WHITE);
        }

    } while (display.nextPage());

    // Update tracking
    _lastDisplayedCharging = currentCharging;

    Serial.printf("Battery indicator updated: %s\n", currentCharging ? "Charging" : "Not charging");
}
