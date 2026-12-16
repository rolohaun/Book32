#include "SoundMgr.h"

#include "Book32FS.h"
#include "Config.h"
#include <ArduinoJson.h>
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "MetalioControls.h"
#include "MetalioAudio.h"
#endif

namespace {
constexpr uint8_t BUZZER_CHANNEL = 7;
constexpr uint16_t BEEP_FREQUENCY_HZ = 2400;
constexpr uint16_t BEEP_DURATION_MS = 35;
constexpr const char* SOUND_CONFIG_PATH = "/sound_config.json";
}

SoundMgr& SoundMgr::getInstance() {
    static SoundMgr instance;
    return instance;
}

bool SoundMgr::isSupported() const {
    return BOOK32_HAS_BUZZER != 0 || BOOK32_HAS_SPEAKER != 0;
}

void SoundMgr::init() {
#if defined(BOARD_METALIO_EINK4_PLUS)
    // Volumes and vibration live in MetalioControls; "enabled" is a touch volume > 0.
    MetalioControls::instance().init();
    _enabled = MetalioControls::instance().settings().touchVolume > 0;
#elif BOOK32_HAS_BUZZER
    _enabled = true;
    if (EbookFS.exists(SOUND_CONFIG_PATH)) {
        File file = EbookFS.open(SOUND_CONFIG_PATH, "r");
        if (file) {
            DynamicJsonDocument doc(128);
            if (deserializeJson(doc, file) == DeserializationError::Ok) {
                _enabled = doc["enabled"] | true;
            }
            file.close();
        }
    }

    ledcSetup(BUZZER_CHANNEL, BEEP_FREQUENCY_HZ, 10);
    ledcAttachPin(PIN_BUZZER, BUZZER_CHANNEL);
    ledcWrite(BUZZER_CHANNEL, 0);
#else
    _enabled = false;
#endif
    _initialized = true;
}

void SoundMgr::beep() {
    if (_held) return;
#if defined(BOARD_METALIO_EINK4_PLUS)
    // A click on the speaker and/or a buzz, as Light & buttons sets them.
    MetalioControls::instance().feedback();
#elif BOOK32_HAS_BUZZER
    if (!_initialized || !_enabled) return;
    ledcWriteTone(BUZZER_CHANNEL, BEEP_FREQUENCY_HZ);
    delay(BEEP_DURATION_MS);
    ledcWriteTone(BUZZER_CHANNEL, 0);
#endif
}

void SoundMgr::tone(unsigned hz) {
#if defined(BOARD_METALIO_EINK4_PLUS)
    // Game tones on the speaker, at the game and music volume (0 = silent).
    auto& controls = MetalioControls::instance();
    const uint8_t volume = controls.settings().volume;
    if (!volume) hz = 0;
    if (hz) controls.holdAmplifier();
    if (hz == _tone) return;
    _tone = hz;
    MetalioAudio::tone(hz, volume);
#elif BOOK32_HAS_BUZZER
    if (!_initialized || hz == _tone) return;
    _tone = hz;
    ledcWriteTone(BUZZER_CHANNEL, hz);
#else
    (void)hz;
#endif
}

void SoundMgr::setEnabled(bool enabled, bool persist) {
    _enabled = isSupported() && enabled;
#if defined(BOARD_METALIO_EINK4_PLUS)
    auto& controls = MetalioControls::instance();
    auto s = controls.settings();
    if (enabled != (s.touchVolume > 0)) {
        s.touchVolume = enabled ? 60 : 0;
        if (persist) controls.save(s);
    }
    return;
#endif
    if (persist) save();
}

void SoundMgr::save() {
#if BOOK32_HAS_BUZZER
    DynamicJsonDocument doc(128);
    doc["enabled"] = _enabled;
    File file = EbookFS.open(SOUND_CONFIG_PATH, FILE_WRITE);
    if (!file) return;
    serializeJson(doc, file);
    file.close();
#endif
}
