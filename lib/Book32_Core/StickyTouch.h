#pragma once
#include "Config.h"

#if BOOK32_HAS_TOUCH

#include <Arduino.h>

class StickyTouch {
public:
    bool begin();
    void stop();
    bool readFrame(bool& touching, uint16_t& nativeX, uint16_t& nativeY);
    bool available() const { return _address != 0; }
#if BOOK32_HAS_MULTITOUCH
    bool readPoints(uint16_t* x, uint16_t* y, uint8_t& count, bool& homePressed);
#endif

#if defined(BOARD_METALIO_EINK4_PLUS)
    // The last bezel PREV (2) or NEXT (3) press, once; HOME goes through readPoints.
    uint8_t takeBezelPress();
#endif

private:
    uint8_t _address = 0;
#if BOOK32_PARALLEL_EPD
    bool _homeKeyDown = false;
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
    uint8_t _bezelKey = 0, _bezelPending = 0;
#endif

    bool probe();
    bool readRegister(uint16_t reg, uint8_t* data, uint8_t length);
    bool writeRegister(uint16_t reg, uint8_t value);
    void resetWithInterruptLevel(uint8_t level);
};

#endif
