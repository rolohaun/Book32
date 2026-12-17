#pragma once
// Fast internal RAM, for data that is read and written all the time.
//
// The Metalio's heap also holds the ESP32-S31's RTC memory (32 KB at
// 0x2E000000). It counts as internal RAM, but measured about 30 times slower
// than PSRAM: a game core, an emulator's stack or the MP3 decoder's stack that
// lands there (which happens when the main heap is short) runs at a crawl.
// DMA-capable memory leaves that region out, so hot data asks for
// BOOK32_FAST_RAM and falls back to PSRAM, never to MALLOC_CAP_INTERNAL alone.
// The RTC region stays in the heap for cold data (TLS buffers live there).
#include <esp_heap_caps.h>

#if defined(BOARD_METALIO_EINK4_PLUS)
#define BOOK32_FAST_RAM (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)
#else
#define BOOK32_FAST_RAM (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#endif

#ifdef __cplusplus
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#if defined(BOARD_METALIO_EINK4_PLUS)
#include <freertos/idf_additions.h>
#endif

// A task that is never deleted and never touches the internal flash (no
// Preferences, no LittleFS). On the Metalio its stack goes in PSRAM: games
// measured as fast there as in internal RAM (2.9 ms a Game Boy frame), and
// the main internal heap is small (about 30 KB free with Wi-Fi on; TLS, the
// SD card's DMA and Bluetooth need what there is). Fast internal RAM only if
// PSRAM has none.
inline BaseType_t createFastTask(TaskFunction_t code, const char* name, uint32_t stackBytes, void* arg,
                                 UBaseType_t priority, TaskHandle_t* handle, BaseType_t core) {
#if defined(BOARD_METALIO_EINK4_PLUS)
    if (xTaskCreatePinnedToCoreWithCaps(code, name, stackBytes, arg, priority, handle, core,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS)
        return pdPASS;
    return xTaskCreatePinnedToCoreWithCaps(code, name, stackBytes, arg, priority, handle, core, BOOK32_FAST_RAM);
#else
    return xTaskCreatePinnedToCore(code, name, stackBytes, arg, priority, handle, core);
#endif
}
#endif
