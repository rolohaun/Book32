#include "AppMgr.h"
#include "Config.h"
#include "InputMgr.h"
#include "RomStorage.h"
#include <esp_heap_caps.h>

AppMgr::AppMgr() {}

AppMgr& AppMgr::getInstance() {
    static AppMgr instance;
    return instance;
}

void AppMgr::registerApp(App* app) {
    apps.push_back(app);
}

void AppMgr::switchTo(int index) {
#if BOOK32_HAS_INKBOY
    if (RomStorage::uploading()) return;
#endif
    if (index == 0) index = home;
    if (index >= 0 && index < apps.size()) {
        // Timed, to see where a slow switch spends its time.
        const uint32_t began = millis();
        const char* from = currentApp ? currentApp->getName() : "none";
        if (currentApp) currentApp->stop();
        const uint32_t stopped = millis();
        currentApp = apps[index];
        currentApp->start(); // Use start() instead of setup()
        const uint32_t started = millis();
        currentApp->draw(); // Initial draw
        InputMgr::getInstance().dropInputBefore(millis());
        // Free internal RAM with every switch: a slow loss shows in the log
        // long before an app runs short (games slow down, SD reads fail).
        Serial.printf("Switch %s -> %s: stop %lu ms, start %lu ms, draw %lu ms; free internal %u (DMA %u, largest %u; slow RTC region used %u), %u tasks\n",
                      from, currentApp->getName(),
                      (unsigned long)(stopped - began), (unsigned long)(started - stopped),
                      (unsigned long)(millis() - started),
                      unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                      unsigned(heap_caps_get_free_size(MALLOC_CAP_DMA)),
                      unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)),
                      unsigned(heap_caps_get_total_size(MALLOC_CAP_RTCRAM) - heap_caps_get_free_size(MALLOC_CAP_RTCRAM)),
                      unsigned(uxTaskGetNumberOfTasks()));
    }
}

void AppMgr::switchTo(const char* name) {
    for (size_t i = 0; i < apps.size(); i++) {
        if (strcmp(apps[i]->getName(), name) == 0) {
            switchTo(i);
            return;
        }
    }
}

void AppMgr::update() {
    if (currentApp) {
        currentApp->update();
    }
}

void AppMgr::draw() {
#if BOOK32_HAS_INKBOY
    // Uploads have the storage card to themselves; on the Sticky it shares
    // the display's SPI bus. Screens catch up when the upload ends.
    if (RomStorage::uploading()) return;
#endif
    if (currentApp) {
        currentApp->draw();
    }
}
