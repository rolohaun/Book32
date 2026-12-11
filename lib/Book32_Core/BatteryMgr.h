#pragma once
#include "SleepDefaults.h"
#include <Arduino.h>
#include <atomic>

// Combined battery status to avoid multiple ADC reads
struct BatteryStatus {
    float voltage;
    int percentage;
    bool charging;
};

class BatteryMgr {
public:
    static BatteryMgr& getInstance();

    void init();

    // Call periodically from main loop to update charge detection and check critical battery
    void update();

    // Preferred: Get all battery info from single cached read
    BatteryStatus getStatus();
    BatteryStatus refreshNow();

    // Legacy methods (still work, but use getStatus() to avoid multiple reads)
    float getVoltage();
    int getPercentage();
    bool isCharging();

    // Check if battery is critically low (should shutdown)
    bool isCriticallyLow();

    // Safely power off the device (deep sleep)
    void shutdownLowBattery();

    // Idle sleep management
    void loadSleepSettings();             // Load from EbookFS
    void resetIdleTimer();                // Call when user interacts
    unsigned long getLastActivityTime() const { return _lastActivityTime; }
    void enterIdleSleep();                // Display sleep screen and sleep
    // Serial "sleep off|on": holds off idle sleep while testing. Not saved;
    // a restart turns idle sleep back on.
    void setIdleSleepSuspended(bool s) { _idleSuspended = s; }
    bool idleSleepSuspended() const { return _idleSuspended; }
    // Draws the cover of the book being read as the sleep screen, with the
    // sleep message under it. Returns false to fall back to the message-only
    // screen (no book yet, no usable cover). Registered by the reader app.
    using SleepCoverRenderer = bool (*)(const String& message);
    void setSleepCoverRenderer(SleepCoverRenderer renderer) { _coverRenderer = renderer; }
    // Draws the sleep cover without sleeping (serial "cover", for tuning).
    bool previewSleepCover() { return _coverRenderer && _coverRenderer("Press BOOT to wake"); }
    void setReaderActive(bool active);    // Enables reader-only idle CPU scaling
    bool cpuReduced() const { return _cpuReduced; }  // idling at 80 MHz

    // Keep the CPU at full speed while long network work runs on another task
    // (an HTTPS handshake at 80 MHz can starve the idle task long enough to
    // trip the task watchdog). Any task may call these; the clock itself is
    // only changed from the main loop. holdFullSpeed() waits up to a second
    // for the main loop to restore 240 MHz.
    void holdFullSpeed();
    void releaseFullSpeed();

    // Status indicator on e-ink display (partial update)
    void drawStatusIndicator();           // Draw charging indicator if state changed

private:
    BatteryMgr();

    // Internal: performs actual ADC read and updates cache
    void updateCache(bool clearStaleCharging = false);

    // Cached values
    BatteryStatus _cachedStatus;
    unsigned long _lastReadTime;
    static const unsigned long CACHE_DURATION_MS = 5000; // Cache for 5 seconds

    // Charge detection via voltage trend
    float _voltageHistory[5];          // Store 5 readings over time (for 2+ minute trend)
    unsigned long _historyTimes[5];    // Timestamps for each reading
    int _historyIndex;                 // Current index in circular buffer
    unsigned long _lastHistoryUpdate;  // Last time we added to history
    float _previousVoltage;            // Previous voltage reading for short-term trend
    static const unsigned long HISTORY_INTERVAL_MS = 30000; // Sample every 30 seconds (better for slow charging)
    static const float CHARGE_THRESHOLD;  // Voltage increase threshold to detect charging
    static const float HIGH_VOLTAGE_THRESHOLD;  // Consider charging if voltage above this (near full)

    // Critical battery threshold
    static const float CRITICAL_VOLTAGE;  // Shutdown below this voltage

    // Spike rejection and false-shutdown protection
    float _lastValidVoltage;              // Last plausible voltage reading
    int _criticalCount;                   // Consecutive critical readings counter
    unsigned long _lastChargingTime;      // Last time charging was detected
    static const int CRITICAL_CONFIRM_COUNT = 3;     // Require N consecutive critical readings
    static const float SPIKE_REJECT_THRESHOLD;       // Max plausible V change per read (0.5V)
    static const unsigned long CHARGING_GRACE_MS = 60000;  // 60s grace after charging detected
    static const unsigned long STALE_CHARGING_MS = 180000; // Drop "charging" after 3 min with no rise

    // Idle sleep settings
    int _sleepTimeoutMinutes;          // 0 = disabled
    String _sleepMessage;
    SleepScreen _sleepScreen = SleepScreen::COVER_AND_MESSAGE;
    bool _lowBatterySleep = false;     // low-battery sleep always shows its warning
    SleepCoverRenderer _coverRenderer = nullptr;
    volatile unsigned long _lastActivityTime;   // Last user interaction (any task)
    bool _readerActive;
    volatile bool _cpuReduced;
    std::atomic<int> _fullSpeedHolds{0};
    bool _sleeping;
    bool _idleSuspended = false;

    // Status indicator tracking
    bool _lastDisplayedCharging;       // Last charging state shown on display
    unsigned long _lastIndicatorUpdate;  // Last time indicator was updated

    // T-Energy-S3 typical divider: Voltage * 2
    // Some boards use different dividers. We'll start with x2.
    // 18650 Range: 3.0V (0%) to 4.2V (100%)
};

// Scoped BatteryMgr::holdFullSpeed() / releaseFullSpeed().
struct FullSpeedHold {
    FullSpeedHold() { BatteryMgr::getInstance().holdFullSpeed(); }
    ~FullSpeedHold() { BatteryMgr::getInstance().releaseFullSpeed(); }
    FullSpeedHold(const FullSpeedHold&) = delete;
    FullSpeedHold& operator=(const FullSpeedHold&) = delete;
};
