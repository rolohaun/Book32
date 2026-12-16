#include "ReaderFontSize.h"
#include "WebMgr.h"
#include <ESPAsyncWebServer.h>
#include <atomic>
#include <memory>
#include <AsyncJson.h>
#include <WiFi.h>
#include <LittleFS.h>
#include <esp_partition.h>
#include <lwip/sockets.h>
#include <lwip/priv/tcp_priv.h>
#include <lwip/priv/tcpip_priv.h>
#include "../Book32_Core/Book32FS.h"
#include "../Book32_Update/GitHubMgr.h"
#include "../Book32_Core/BatteryMgr.h"
#include "../Apps/AppTodo/AppTodo.h"
#include "../Apps/AppReader/ReaderChapters.h"
#include "../Book32_Core/AppMgr.h"
#include "../Book32_Core/DisplayMgr.h"
#include "../Book32_Core/SoundMgr.h"
#include "../Book32_Core/SleepDefaults.h"
#include "../../include/Config.h"
#include "RomUpload.h"
#include "LilygoControls.h"
#if defined(BOARD_METALIO_EINK4_PLUS)
#include "MetalioControls.h"
#endif
#include "../Book32_Core/GamepadMgr.h"
#include "../Book32_Core/AppSelection.h"
#include "../Book32_Core/ShelfName.h"

static const char* READER_PROGRESS_PATH = "/reader_progress.json";

// Web "Check for updates": result of the latest check, made off async_tcp.
static std::atomic<bool> s_webUpdateCheckRunning{false};
static SemaphoreHandle_t s_webUpdateCheckMutex = xSemaphoreCreateMutex();
static String s_webUpdateCheckJson;

static void webUpdateCheckTask(void*) {
    UpdateInfo info = GitHubMgr::getInstance().checkUpdate(SYSTEM_VERSION);

    DynamicJsonDocument doc(1024);
    doc["hasUpdate"] = info.available;
    doc["latest"] = info.version;
    doc["current"] = SYSTEM_VERSION;
    doc["hasFirmware"] = info.hasFirmware;
    doc["hasFilesystem"] = info.hasFilesystem;
    doc["release_notes"] = info.notes;
    String json;
    serializeJson(doc, json);

    if (info.available) {
        Serial.printf("Update available: %s\n", info.version.c_str());
    } else {
        Serial.println("No update available");
    }

    xSemaphoreTake(s_webUpdateCheckMutex, portMAX_DELAY);
    s_webUpdateCheckJson = json;
    xSemaphoreGive(s_webUpdateCheckMutex);
    s_webUpdateCheckRunning = false;
    vTaskDelete(nullptr);
}

// Storage figures for /api/status. LittleFS usedBytes() walks every block of
// every book, and flash reads stall the other core: ~1.7 s at the reader's
// 80 MHz. The page polls status every 5 s, so measuring there froze the main
// loop and, alongside the page's own downloads, held async_tcp past the task
// watchdog. Measure once at startup and again in the background after books
// change; status serves the cached figures.
static std::atomic<uint64_t> s_ebookUsed{0};
static std::atomic<uint64_t> s_ebookTotal{0};
static std::atomic<size_t> s_systemFree{0};
static std::atomic<bool> s_storageMeasured{false};
static std::atomic<bool> s_storageMeasuring{false};
static std::atomic<bool> s_storageStale{false};

static void measureStorage() {
    FullSpeedHold fullSpeed;
    s_ebookTotal = ebookStorageTotalBytes();
    s_ebookUsed = ebookStorageUsedBytes();
    s_systemFree = SystemFS.totalBytes() - SystemFS.usedBytes();
    s_storageMeasured = true;
}

static void storageMeasureTask(void*) {
    do {
        s_storageStale = false;
        measureStorage();
    } while (s_storageStale);  // Books changed again while measuring
    s_storageMeasuring = false;
    vTaskDelete(nullptr);
}

// Call after books (or ROMs) are added or removed, from any task.
void invalidateStorageStats() {
    s_storageStale = true;
    if (s_storageMeasuring.exchange(true)) return;  // The running pass re-measures
    if (xTaskCreatePinnedToCore(storageMeasureTask, "StorageStats", 4096, nullptr, 1,
                                nullptr, tskNO_AFFINITY) != pdPASS) {
        s_storageMeasuring = false;
    }
}

WebMgr::WebMgr() {
    server = new AsyncWebServer(80);
}

WebMgr& WebMgr::getInstance() {
    static WebMgr instance;
    return instance;
}

static void listFiles(fs::FS &fs, const char * dirname, uint8_t levels) {
#if BOOK32_VERBOSE_BOOT_LOG
    Serial.printf("Listing directory: %s\n", dirname);
    File root = fs.open(dirname);
    if(!root){
        Serial.println("- failed to open directory");
        return;
    }
    if(!root.isDirectory()){
        Serial.println("- not a directory");
        root.close();
        return;
    }

    File file = root.openNextFile();
    while(file){
        if(file.isDirectory()){
            Serial.printf("  DIR : %s\n", file.name());
            if(levels){
                listFiles(fs, file.path(), levels -1);
            }
        } else {
            Serial.printf("  FILE: %s  SIZE: %d\n", file.name(), file.size());
        }
        file.close();
        file = root.openNextFile();
    }
    root.close();
#else
    (void)fs;
    (void)dirname;
    (void)levels;
#endif
}

static bool partitionLooksBlank(const esp_partition_t* partition) {
    if (!partition) return false;

    uint8_t buffer[256];
    size_t bytesToCheck = min((size_t)4096, (size_t)partition->size);
    for (size_t offset = 0; offset < bytesToCheck; offset += sizeof(buffer)) {
        size_t readLen = min(sizeof(buffer), bytesToCheck - offset);
        if (esp_partition_read(partition, offset, buffer, readLen) != ESP_OK) {
            return false;
        }
        for (size_t i = 0; i < readLen; i++) {
            if (buffer[i] != 0xFF) {
                return false;
            }
        }
    }

    return true;
}

void WebMgr::mountFilesystems() {
#if BOOK32_VERBOSE_BOOT_LOG
    Serial.println("\n========== PARTITION TABLE DUMP ==========");
    
    // Iterate through ALL partitions on the chip
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
    while (it != NULL) {
        const esp_partition_t* part = esp_partition_get(it);
        Serial.printf("  [%s] type=%d subtype=0x%02X addr=0x%06X size=0x%06X (%dKB)\n",
            part->label,
            part->type,
            part->subtype,
            part->address,
            part->size,
            part->size / 1024);
        it = esp_partition_next(it);
    }
    esp_partition_iterator_release(it);
    
    Serial.println("===========================================\n");
#endif
    Serial.println("=== Mounting Filesystems ===");
    
    // Look for "spiffs" partition specifically
    const esp_partition_t* spiffsPart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "spiffs");
    if (spiffsPart) {
#if BOOK32_VERBOSE_BOOT_LOG
        Serial.printf("Found 'spiffs' partition at 0x%06X, size %dKB\n", spiffsPart->address, spiffsPart->size/1024);
#endif
    } else {
        Serial.println("ERROR: No partition with label 'spiffs' and subtype SPIFFS found!");
        
#if BOOK32_VERBOSE_BOOT_LOG
        // Try to find ANY spiffs-subtype partition
        const esp_partition_t* anySpiffs = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, NULL);
        if (anySpiffs) {
            Serial.printf("Found unlabeled SPIFFS partition '%s' at 0x%06X\n", anySpiffs->label, anySpiffs->address);
        }
#endif
    }
    
    // Mount SystemFS
    bool sysOK = SystemFS.begin(true, "/littlefs", 10, "spiffs");
    if (sysOK) {
        Serial.printf("SystemFS OK: %u / %u bytes used\n", SystemFS.usedBytes(), SystemFS.totalBytes());
        listFiles(SystemFS, "/", 1);
    } else {
        Serial.println("WARNING: SystemFS mount FAILED!");
    }

    // Look for "ebooks" partition (now uses custom subtype 0x82 to avoid uploadfs conflict)
    const esp_partition_t* ebooksPart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "ebooks");
    if (ebooksPart) {
#if BOOK32_VERBOSE_BOOT_LOG
        Serial.printf("Found 'ebooks' partition at 0x%06X, size %dKB\n", ebooksPart->address, ebooksPart->size/1024);
#endif
    } else {
        Serial.println("WARNING: No partition with label 'ebooks' found!");
    }

    // Sticky prefers its MicroSD card; both models fall back to a dedicated
    // internal LittleFS partition without formatting existing user data.
    bool ebookOK = beginEbookStorage(partitionLooksBlank(ebooksPart));

    if (ebookOK) {
#if BOOK32_VERBOSE_BOOT_LOG
        // usedBytes() walks the whole filesystem (every book on internal
        // flash), so only pay for it when diagnosing storage.
        Serial.printf("EbookFS OK: %llu / %llu bytes used (%s)\n",
                      ebookStorageUsedBytes(), ebookStorageTotalBytes(),
                      ebookStorageUsesSD() ? "MicroSD" : "internal flash");
#else
        Serial.printf("EbookFS OK (%s)\n", ebookStorageUsesSD() ? "MicroSD" : "internal flash");
#endif
        listFiles(EbookFS, "/", 1);
    } else {
        Serial.println("ERROR: EbookFS mount failed! Ebooks partition is not available.");
    }
    
    Serial.println("============================\n");
}

// The Wi-Fi setup page closes its connections first, so they wait in TIME_WAIT
// on port 80 for up to two minutes and block our bind. Those belong to a page
// that is gone, so drop them (on the lwIP thread, which owns the list).
struct DropTimeWait {
    tcpip_api_call_data call;
    uint16_t port;
};

static err_t dropTimeWaitOnLwip(tcpip_api_call_data* call) {
    const uint16_t port = reinterpret_cast<DropTimeWait*>(call)->port;
    for (tcp_pcb* pcb = tcp_tw_pcbs; pcb;) {
        tcp_pcb* next = pcb->next;
        if (pcb->local_port == port) tcp_abort(pcb);
        pcb = next;
    }
    return ERR_OK;
}

static bool portFree(uint16_t port) {
    const int s = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return true;  // Let the server try
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    const bool bound = lwip_bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
    lwip_close(s);
    return bound;
}

void WebMgr::init() {
    if (_initialized) return;
    if (!_endpointsConfigured) {
#if BOOK32_HAS_INKBOY
        // Cartridge RTC catch-up uses UTC; synchronization is asynchronous.
        configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");
#endif
        setupEndpoints();
        _endpointsConfigured = true;
    }
    // AsyncTCP keeps a freed connection after a failed bind and frees it again
    // in end(), so only start when port 80 can be had.
    DropTimeWait drop = {};
    drop.port = 80;
    tcpip_api_call(dropTimeWaitOnLwip, &drop.call);
    bool available = portFree(80);
    for (int tries = 0; !available && tries < 20; ++tries) {
        delay(250);
        available = portFree(80);
    }
    if (!available) {
        Serial.println("Web Server not started: port 80 is busy");
        return;
    }
    if (!s_storageMeasured) measureStorage();  // Before the first /api/status
    server->begin();
    _initialized = true;
    Serial.println("Web Server Started");
}

void WebMgr::stop() {
    if (!_initialized) return;
    server->end();
    _initialized = false;
    Serial.println("Web Server Stopped");
}

void WebMgr::update() {
    // Apply a pending display rotation from the main loop (never draw on the
    // async server task). Repaints whatever app is currently on screen.
    if (_pendingRotation != 0) {
        int rot = _pendingRotation;
        _pendingRotation = 0;
        DisplayMgr::getInstance().setRotation(rot);
        App* current = AppMgr::getInstance().getCurrentApp();
        if (current) current->forceRedraw();
    }

    // Apply a pending reading font-size change from the main loop.
    if (_pendingReaderFontSize != 0) {
        int px = _pendingReaderFontSize;
        _pendingReaderFontSize = 0;
        for (auto* app : AppMgr::getInstance().getApps()) {
            if (strcmp(app->getName(), "eReader") == 0) {
                app->applyFontSize(px);
                break;
            }
        }
    }

    if (_pendingReaderPageTurn >= 0) {
        const uint8_t style = uint8_t(_pendingReaderPageTurn);
        _pendingReaderPageTurn = -1;
        for (auto* app : AppMgr::getInstance().getApps()) {
            if (strcmp(app->getName(), "eReader") == 0) {
                app->applyPageTurn(style);
                break;
            }
        }
    }

    if (_pendingReaderFontFamily >= 0) {
        bool useOpenSans = _pendingReaderFontFamily == 1;
        _pendingReaderFontFamily = -1;
        for (auto* app : AppMgr::getInstance().getApps()) {
            if (strcmp(app->getName(), "eReader") == 0) {
                app->applyFontFamily(useOpenSans);
                break;
            }
        }
    }

    // Build a chapter list the web page asked for (see /api/chapters).
    if (_chapterState.load() == CHAPTERS_PENDING) {
        String json;
        ReaderChapters::buildList(_chapterFile, json);
        _chapterJson = json;
        _chapterState.store(CHAPTERS_READY);
    }

    // Check if OTA was requested from web UI
    if (_otaPending) {
        _otaPending = false;
        Serial.println("Scheduling OTA update in separate task...");
        
        // Stop the web server to free up async_tcp and memory
        stop();
        delay(100);  // Give time for connections to close
        
        // Create OTA task with 16KB stack (OTA needs significant stack space)
        xTaskCreatePinnedToCore(
            [](void* param) {
                Serial.println("OTA task started");
                GitHubMgr::getInstance().performFullUpdate(SYSTEM_VERSION);
                Serial.println("OTA task complete, restarting...");
                vTaskDelay(100 / portTICK_PERIOD_MS);
                ESP.restart();
            },
            "OTA_Task",
            16384,  // 16KB stack
            nullptr,
            1,      // Priority
            nullptr,
            1       // Core 1
        );
    }
}

// Helper: Save original filename to metadata
void saveBookMetadata(const String& truncatedName, const String& originalName) {
    DynamicJsonDocument doc(4096);
    
    File metaFile = SystemFS.open("/books_meta.json", FILE_READ);
    if (metaFile) {
        DeserializationError error = deserializeJson(doc, metaFile);
        metaFile.close();
        if (error) {
            Serial.println("Failed to parse metadata, creating new");
            doc.clear();
        }
    }
    
    doc[truncatedName] = originalName;
    
    metaFile = SystemFS.open("/books_meta.json", FILE_WRITE);
    if (metaFile) {
        serializeJson(doc, metaFile);
        metaFile.close();
        Serial.printf("Saved metadata: %s -> %s\n", truncatedName.c_str(), originalName.c_str());
    } else {
        Serial.println("Failed to save metadata");
    }
}

String getOriginalFilename(const String& truncatedName) {
    File metaFile = SystemFS.open("/books_meta.json", FILE_READ);
    if (!metaFile) {
        return truncatedName;
    }
    
    DynamicJsonDocument doc(4096);
    DeserializationError error = deserializeJson(doc, metaFile);
    metaFile.close();
    
    if (error) {
        return truncatedName;
    }
    
    if (doc.containsKey(truncatedName)) {
        return doc[truncatedName].as<String>();
    }
    return truncatedName;
}

void removeBookMetadata(const String& truncatedName) {
    File metaFile = SystemFS.open("/books_meta.json", FILE_READ);
    if (!metaFile) return;
    
    DynamicJsonDocument doc(4096);
    DeserializationError error = deserializeJson(doc, metaFile);
    metaFile.close();
    
    if (error) return;
    
    doc.remove(truncatedName);
    
    metaFile = SystemFS.open("/books_meta.json", FILE_WRITE);
    if (metaFile) {
        serializeJson(doc, metaFile);
        metaFile.close();
    }
}

void removeBookProgress(const String& filename) {
    if (!EbookFS.exists(READER_PROGRESS_PATH)) return;

    File file = EbookFS.open(READER_PROGRESS_PATH, "r");
    if (!file) return;

    DynamicJsonDocument doc(4096);
    DeserializationError error = deserializeJson(doc, file);
    file.close();
    if (error) return;

    String path = "/" + filename;
    JsonObject books = doc["books"].as<JsonObject>();
    if (!books.isNull()) {
        books.remove(path);
    }

    String lastBook = doc["lastBook"] | "";
    if (lastBook == path) {
        doc["lastBook"] = "";
        doc["resumeOnBoot"] = false;
    }

    File out = EbookFS.open(READER_PROGRESS_PATH, FILE_WRITE);
    if (out) {
        serializeJson(doc, out);
        out.close();
    }
}

// Book uploads, one at a time. On the touch boards an upload also holds the
// storage lease (RomStorage::Upload), which pauses screen updates: the
// Sticky's card shares its SPI bus with the display, and a redraw in the
// middle of a large upload made the card reject a write.
static AsyncWebServerRequest* bookUploadOwner = nullptr;
static File bookUploadFile;
static String bookUploadPath;
static String bookUploadOriginal;
static bool bookUploadFailed = false;  // A write failed: answer with an error
static bool bookUploadDone = false;
static bool bookUploadLeased = false;
static bool bookUploadMusic = false;  // ?dir=music: an MP3 for the Music app (Metalio)
// Network packets are about 1.4 KB; cards write far better in large blocks.
static constexpr size_t BOOK_UPLOAD_BLOCK = 64 * 1024;
static uint8_t* bookUploadBlock = nullptr;
static size_t bookUploadBlockUsed = 0;

// Ends the current upload: an unfinished one (the connection dropped) is
// removed, so no cut-off book is left in the library.
static void endBookUpload() {
    invalidateStorageStats();
    if (bookUploadFile) {
        bookUploadFile.close();
        if (!bookUploadDone) {
            EbookFS.remove(bookUploadPath);
            Serial.printf("Upload interrupted: removed %s\n", bookUploadPath.c_str());
        }
    }
#if BOOK32_HAS_INKBOY
    if (bookUploadLeased) RomStorage::release(RomStorage::Upload);
#endif
    bookUploadLeased = false;
    bookUploadOwner = nullptr;
}

static void bookUploadWriteFailed(size_t index) {
    Serial.printf("Upload failed writing %s at %u bytes\n", bookUploadPath.c_str(), static_cast<unsigned>(index));
    bookUploadFile.close();
    EbookFS.remove(bookUploadPath);
    bookUploadFailed = true;
}

static size_t bookUploadWritten = 0;

// The Sticky's card now and then rejects a write during a long upload (a CRC
// or token error); writing the block again after reopening the file works.
static bool bookUploadWrite(const uint8_t* data, size_t length) {
    for (int attempt = 0; attempt < 6; attempt++) {
        if (attempt) {
            bookUploadFile.close();
            delay(100 * attempt);
            bookUploadFile = EbookFS.open(bookUploadPath, "r+");
            if (!bookUploadFile || !bookUploadFile.seek(bookUploadWritten)) continue;
            Serial.printf("Upload: writing again at %u bytes (attempt %d)\n",
                          static_cast<unsigned>(bookUploadWritten), attempt + 1);
        }
        if (bookUploadFile.write(data, length) == length) {
            bookUploadWritten += length;
            return true;
        }
    }
    return false;
}

static void bookUploadFlush(size_t index) {
    if (bookUploadFile && bookUploadBlockUsed && !bookUploadWrite(bookUploadBlock, bookUploadBlockUsed)) {
        bookUploadWriteFailed(index);
    }
    bookUploadBlockUsed = 0;
}

void WebMgr::setupEndpoints() {
    // API: Status
    server->on("/api/status", HTTP_GET, [this](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(1024);

        unsigned long totalSeconds = millis() / 1000;
        unsigned long hours = totalSeconds / 3600;
        unsigned long minutes = (totalSeconds % 3600) / 60;
        unsigned long seconds = totalSeconds % 60;
        char uptimeStr[20];
        snprintf(uptimeStr, sizeof(uptimeStr), "%luh %lum %lus", hours, minutes, seconds);
        doc["uptime"] = uptimeStr;
        doc["uptimeSeconds"] = totalSeconds;

        doc["rssi"] = WiFi.RSSI();
        doc["battery"] = BatteryMgr::getInstance().getPercentage();
        doc["voltage"] = BatteryMgr::getInstance().getVoltage();
        doc["charging"] = BatteryMgr::getInstance().isCharging();
        doc["version"] = SYSTEM_VERSION;
        doc["device"] = DEVICE_NAME;
        {
            AppSelection& apps = AppSelection::getInstance();
            JsonObject enabled = doc.createNestedObject("apps");
            enabled["todo"] = apps.enabled(AppSelection::TODO);
            enabled["klipper"] = apps.enabled(AppSelection::KLIPPER);
            enabled["inkade"] = BOOK32_HAS_INKBOY && apps.enabled(AppSelection::INKADE);
        }
#if BOOK32_HAS_INKBOY
        doc["romUpload"] = AppSelection::getInstance().enabled(AppSelection::INKADE);
        doc["romMaxBytes"] = INK_ROM_MAX_BYTES;
#endif
#if BOOK32_PARALLEL_EPD
        doc["lilygoControls"] = true;  // grayscale page options
#endif
#if defined(BOARD_METALIO_EINK4_PLUS)
        doc["metalioControls"] = true;  // light warmth, touch sound and seven keys
        // The Music app, when it is installed: MP3 uploads to /music.
        doc["music"] = AppSelection::getInstance().enabled(AppSelection::MUSIC);
#endif
#if BOOK32_HAS_PAGE_BOOKS
        // PDFs and CBZs are converted in the browser to pages of this size.
        doc["pageBooks"] = true;
        doc["pageWidth"] = 2 * SCREEN_WIDTH;
        doc["pageHeight"] = 2 * SCREEN_HEIGHT;
#endif

        if (s_storageMeasured) {
            const uint64_t total = s_ebookTotal, used = s_ebookUsed;
            doc["freeSpace"] = total - used;
            doc["totalSpace"] = total;
            doc["usedSpace"] = used;
            doc["systemFree"] = (size_t)s_systemFree;
        }
        doc["ebookStorage"] = ebookStorageUsesSD() ? "sd" : "internal";

        serializeJson(doc, *response);
        request->send(response);
    });

#if BOOK32_HAS_INKBOY
    RomUpload::configure(server);
#endif
    // API: List Books from EbookFS
    server->on("/api/books", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(2048);
        JsonArray books = doc.createNestedArray("books");

        File root = EbookFS.open("/");
        if (root && root.isDirectory()) {
            File file = root.openNextFile();
            while (file) {
                String name = file.name();
                if (name.endsWith(".epub") || name.endsWith(".ttf") || name.endsWith(".cbz")) {
                    JsonObject book = books.createNestedObject();
                    String displayName = getOriginalFilename(name);
                    book["name"] = displayName;
                    book["filename"] = name;
                    book["size"] = file.size();
                }
                file.close();
                file = root.openNextFile();
            }
            root.close();
        }

        serializeJson(doc, *response);
        request->send(response);
    });

    // API: Upload Book to EbookFS
    server->on("/api/books/upload", HTTP_POST,
        [](AsyncWebServerRequest *request) {
            if (request->_tempObject) {  // Refused at the start (see below)
                request->send(409, "text/plain", "Another upload or a game is using the storage card. Try again in a moment.");
                return;
            }
            const bool saved = bookUploadOwner == request && bookUploadDone && !bookUploadFailed;
            if (bookUploadOwner == request) endBookUpload();
            if (saved) request->send(200, "text/plain", "Upload Complete");
            else request->send(500, "text/plain", "The book could not be saved. Check the storage card and free space.");
        },
        [](AsyncWebServerRequest *request, String filename, size_t index, uint8_t *data, size_t len, bool final) {
            if (index == 0) {
                bool refused = bookUploadOwner != nullptr;
#if BOOK32_HAS_INKBOY
                if (!refused) {
                    refused = !RomStorage::acquire(RomStorage::Upload);
                    bookUploadLeased = !refused;
                }
#endif
                if (refused) {
                    if (!request->_tempObject) request->_tempObject = calloc(1, 1);  // Freed by the server
                    return;
                }
                bookUploadOwner = request;
                request->onDisconnect([request]() {
                    if (bookUploadOwner == request) endBookUpload();
                });
                if (request->client()) {
                    // A card can pause for a few seconds while it reorganizes;
                    // don't drop the connection over it (the default is 3 s).
                    request->client()->setRxTimeout(30);
                }
                if (!bookUploadBlock) bookUploadBlock = static_cast<uint8_t*>(ps_malloc(BOOK_UPLOAD_BLOCK));
                bookUploadBlockUsed = 0;
                bookUploadWritten = 0;
                bookUploadFailed = false;
                bookUploadDone = false;
                bookUploadOriginal = filename;
                String safeName = filename;
                bookUploadMusic = false;
#if defined(BOARD_METALIO_EINK4_PLUS)
                bookUploadMusic = request->hasParam("dir") && request->getParam("dir")->value() == "music";
                if (bookUploadMusic && !EbookFS.exists("/music")) EbookFS.mkdir("/music");
#endif
                const String uploadDir = bookUploadMusic ? "/music/" : "/";
                // Song titles keep more of their name (the card is FAT, long names are fine).
                const unsigned nameLimit = bookUploadMusic ? 80 : 28;

                int lastSlash = safeName.lastIndexOf('/');
                if (lastSlash >= 0) safeName = safeName.substring(lastSlash + 1);
                lastSlash = safeName.lastIndexOf('\\');
                if (lastSlash >= 0) safeName = safeName.substring(lastSlash + 1);

                if (safeName.length() > nameLimit) {
                    int dotPos = safeName.lastIndexOf('.');
                    String ext = (dotPos != -1) ? safeName.substring(dotPos) : "";
                    safeName = safeName.substring(0, nameLimit - ext.length()) + ext;
                }

                String testPath = uploadDir + safeName;
                if (EbookFS.exists(testPath)) {
                    int dotPos = safeName.lastIndexOf('.');
                    String baseName = (dotPos != -1) ? safeName.substring(0, dotPos) : safeName;
                    String ext = (dotPos != -1) ? safeName.substring(dotPos) : "";
                    
                    if (baseName.length() > nameLimit - 8) baseName = baseName.substring(0, nameLimit - 8);

                    int suffix = 1;
                    while (suffix < 100) {
                        safeName = baseName + "_" + String(suffix) + ext;
                        testPath = uploadDir + safeName;
                        if (!EbookFS.exists(testPath)) break;
                        suffix++;
                    }
                }

                bookUploadPath = uploadDir + safeName;
                Serial.printf("Upload Start: %s (original: %s)\n", bookUploadPath.c_str(), filename.c_str());
                bookUploadFile = EbookFS.open(bookUploadPath, FILE_WRITE);
                if (!bookUploadFile) bookUploadFailed = true;
            }
            if (bookUploadOwner != request) return;

            // A large manga upload takes minutes: it counts as activity, so
            // idle sleep never cuts it off.
            BatteryMgr::getInstance().resetIdleTimer();
            if (bookUploadFile && len) {
                if (!bookUploadBlock) {
                    if (!bookUploadWrite(data, len)) bookUploadWriteFailed(index);
                } else {
                    for (size_t done = 0; bookUploadFile && done < len;) {
                        const size_t take = min(len - done, BOOK_UPLOAD_BLOCK - bookUploadBlockUsed);
                        memcpy(bookUploadBlock + bookUploadBlockUsed, data + done, take);
                        bookUploadBlockUsed += take;
                        done += take;
                        if (bookUploadBlockUsed == BOOK_UPLOAD_BLOCK) bookUploadFlush(index);
                    }
                }
            }

            if (final) {
                if (bookUploadBlock) bookUploadFlush(index);
                if (bookUploadFile) {
                    bookUploadFile.close();
                    bookUploadDone = true;
                    String truncatedName = bookUploadPath.substring(1);
                    String origName = bookUploadOriginal;
                    int lastSlash = origName.lastIndexOf('/');
                    if (lastSlash >= 0) origName = origName.substring(lastSlash + 1);
                    lastSlash = origName.lastIndexOf('\\');
                    if (lastSlash >= 0) origName = origName.substring(lastSlash + 1);

                    if (!bookUploadMusic) saveBookMetadata(truncatedName, origName);

                }
            }
        }
    );

#if defined(BOARD_METALIO_EINK4_PLUS)
    // API: songs for the Music app, in /music on the card. Uploads go through
    // /api/books/upload?dir=music (same block writes and retries as books).
    server->on("/api/music", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(16384);
        JsonArray songs = doc.createNestedArray("songs");
        File root = EbookFS.open("/music");
        if (root && root.isDirectory()) {
            for (File file = root.openNextFile(); file; file = root.openNextFile()) {
                String name = file.name();
                name = name.substring(name.lastIndexOf('/') + 1);
                if (!file.isDirectory() && !name.startsWith(".") && name.length() > 4 &&
                    name.substring(name.length() - 4).equalsIgnoreCase(".mp3")) {
                    JsonObject song = songs.createNestedObject();
                    song["name"] = name;
                    song["size"] = file.size();
                }
                file.close();
            }
            root.close();
        }
        serializeJson(doc, *response);
        request->send(response);
    });

    server->on("/api/music/delete", HTTP_DELETE, [](AsyncWebServerRequest *request) {
        if (!request->hasParam("name")) { request->send(400, "text/plain", "Missing name"); return; }
        const String name = request->getParam("name")->value();
        if (name.indexOf('/') >= 0 || name.indexOf('\\') >= 0 || name.indexOf("..") >= 0) {
            request->send(400, "text/plain", "Bad name");
            return;
        }
        const String path = "/music/" + name;
        if (!EbookFS.exists(path)) { request->send(404, "text/plain", "Not found"); return; }
        if (!EbookFS.remove(path)) { request->send(500, "text/plain", "Delete failed"); return; }
        Serial.printf("Deleted: %s\n", path.c_str());
        invalidateStorageStats();
        request->send(200, "text/plain", "Deleted");
    });
#endif

    // API: Delete Book from EbookFS
    // API: a book's chapters. Answered at once from the list the reader saved;
    // otherwise queued for the main loop (202) and the page polls.
    server->on("/api/chapters", HTTP_GET, [this](AsyncWebServerRequest *request) {
        if (!request->hasParam("file")) {
            request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Missing book\"}");
            return;
        }
        const String file = request->getParam("file")->value();
        if (!file.endsWith(".epub") || file.indexOf('/') >= 0 || file.indexOf("..") >= 0) {
            request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Chapters are only available for EPUB books\"}");
            return;
        }
        String json;
        if (ReaderChapters::savedList(file, json)) {
            request->send(200, "application/json", json);
            return;
        }
        const uint8_t state = _chapterState.load();
        if (state == CHAPTERS_READY && _chapterFile == file && !request->hasParam("start")) {
            request->send(200, "application/json", _chapterJson);  // the error from opening it
            return;
        }
        if (state != CHAPTERS_PENDING) {
            _chapterFile = file;
            _chapterState.store(CHAPTERS_PENDING);
        }
        request->send(202, "application/json", "{\"status\":\"loading\"}");
    });

    // API: start a book at a chapter from the list above.
    server->on("/api/chapter/start", HTTP_POST, [this](AsyncWebServerRequest *request) {
        if (!request->hasParam("file") || !request->hasParam("chapter")) {
            request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Missing book or chapter\"}");
            return;
        }
        const String file = request->getParam("file")->value();
        const String chapterText = request->getParam("chapter")->value();
        const int chapter = chapterText.toInt();
        if ((chapter == 0 && chapterText != "0") || !ReaderChapters::savePosition(file, chapter)) {
            request->send(409, "application/json", "{\"status\":\"error\",\"message\":\"Could not save that chapter. Reload the list and try again.\"}");
            return;
        }
        request->send(200, "application/json", "{\"status\":\"ok\"}");
    });

    server->on("/api/books/delete", HTTP_DELETE, [](AsyncWebServerRequest *request) {
        if (!request->hasParam("name")) {
            request->send(400, "text/plain", "Missing name param");
            return;
        }

        String filename = request->getParam("name")->value();
        String path = "/" + filename;

        if (EbookFS.exists(path)) {
            if (EbookFS.remove(path)) {
                Serial.printf("Deleted: %s\n", path.c_str());
                removeBookMetadata(filename);
                removeBookProgress(filename);
                ReaderChapters::forget(filename);
                String thumbPath = "/covers/" + filename;
                thumbPath.replace(".epub", ".thumb");
                if (EbookFS.exists(thumbPath)) EbookFS.remove(thumbPath);
                String coverPath = "/covers/" + filename;
                coverPath.replace(".epub", ".cover");
                coverPath.replace(".EPUB", ".cover");
                if (EbookFS.exists(coverPath)) EbookFS.remove(coverPath);
                String cover2Path = "/covers/" + filename;
                cover2Path.replace(".epub", ".cover2");
                cover2Path.replace(".EPUB", ".cover2");
                if (EbookFS.exists(cover2Path)) EbookFS.remove(cover2Path);
                invalidateStorageStats();
                request->send(200, "text/plain", "Deleted");
            } else {
                request->send(500, "text/plain", "Delete failed");
            }
        } else {
            request->send(404, "text/plain", "Not found");
        }
    });

    // API: Check for Updates
    // The HTTPS request to GitHub takes seconds, so it runs on its own task:
    // blocking async_tcp that long trips the task watchdog. The response
    // answers "try again" (re-polled by the server) until the result is in.
    server->on("/api/check_update", HTTP_GET, [](AsyncWebServerRequest *request) {
        if (!s_webUpdateCheckRunning.exchange(true)) {
            Serial.println("Checking for updates...");
            if (xTaskCreatePinnedToCore(webUpdateCheckTask, "WebUpdateCheck", 8192, nullptr, 1,
                                        nullptr, tskNO_AFFINITY) != pdPASS) {
                s_webUpdateCheckRunning = false;
                request->send(503, "application/json", "{\"error\":\"Busy, try again\"}");
                return;
            }
        }
        std::shared_ptr<String> body = std::make_shared<String>();
        AsyncWebServerResponse* response = request->beginChunkedResponse("application/json",
            [body](uint8_t* buffer, size_t maxLen, size_t index) -> size_t {
                if (index == 0 && body->isEmpty()) {
                    if (s_webUpdateCheckRunning) return RESPONSE_TRY_AGAIN;
                    xSemaphoreTake(s_webUpdateCheckMutex, portMAX_DELAY);
                    *body = s_webUpdateCheckJson;
                    xSemaphoreGive(s_webUpdateCheckMutex);
                }
                if (index >= body->length()) return 0;
                size_t n = std::min(maxLen, body->length() - index);
                memcpy(buffer, body->c_str() + index, n);
                return n;
            });
        request->send(response);
    });

    // API: Perform Full Update (firmware + filesystem)
    // Sets flag to perform OTA from main loop (avoids blocking async_tcp)
    server->on("/api/update/all", HTTP_POST, [](AsyncWebServerRequest *request) {
        request->send(200, "text/plain", "Update scheduled - will start in a moment");
        Serial.println("OTA update requested via web UI, scheduling...");
        WebMgr::getInstance()._otaPending = true;
    });

    // API: Reader Settings - GET
    server->on("/api/settings/reader", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(768);
        doc["fontPx"] = ReaderFontSize::defaultPx();
        doc["fontPxMin"] = ReaderFontSize::MIN_PX;
        doc["fontPxMax"] = ReaderFontSize::MAX_PX;
        // The page-turn styles this reader has (touch boards; Flip where BOOK32_HAS_PAGE_FLIP).
        doc["pageTurnStyles"] = BOOK32_HAS_TOUCH ? ReaderFontSize::TURN_COUNT : 0;
        doc["pageTurn"] = "standard";

        // Try to load existing settings
        File file;
        if (EbookFS.exists("/reader_config.json")) {
            file = EbookFS.open("/reader_config.json", "r");
        } else if (SystemFS.exists("/reader_config.json")) {
            file = SystemFS.open("/reader_config.json", "r");
        }

        if (file) {
            DynamicJsonDocument savedDoc(768);
            if (!deserializeJson(savedDoc, file)) {
                doc["fontPx"] = ReaderFontSize::fromConfig(savedDoc);
                doc["pageTurn"] = ReaderFontSize::pageTurnKey(
                    ReaderFontSize::pageTurnFromKey(savedDoc["pageTurn"] | "standard"));
                doc["refreshFrequency"] = savedDoc["refreshFrequency"] | READER_FULL_REFRESH_INTERVAL_DEFAULT;
                doc["fontSize"] = savedDoc["fontSize"] | READER_FONT_SIZE_DEFAULT;
                doc["fontFamily"] = savedDoc["fontFamily"] | READER_FONT_FAMILY_DEFAULT;
                doc["showChapter"] = savedDoc["showChapter"] | true;
                doc["showPageNumber"] = savedDoc["showPageNumber"] | true;
                doc["showReadingPercentage"] = savedDoc["showReadingPercentage"] | true;
                doc["mangaRightToLeft"] = savedDoc["mangaRightToLeft"] | false;
                doc["grayPages"] = savedDoc["grayPages"] | true;
                doc["grayZoom"] = savedDoc["grayZoom"] | false;
            } else {
                doc["refreshFrequency"] = READER_FULL_REFRESH_INTERVAL_DEFAULT;
                doc["fontSize"] = READER_FONT_SIZE_DEFAULT;
                doc["fontFamily"] = READER_FONT_FAMILY_DEFAULT;
                doc["showChapter"] = true;
                doc["showPageNumber"] = true;
                doc["showReadingPercentage"] = true;
            }
            file.close();
        } else {
            doc["refreshFrequency"] = READER_FULL_REFRESH_INTERVAL_DEFAULT;
            doc["fontSize"] = READER_FONT_SIZE_DEFAULT;
            doc["fontFamily"] = READER_FONT_FAMILY_DEFAULT;
            doc["showChapter"] = true;
            doc["showPageNumber"] = true;
            doc["showReadingPercentage"] = true;
        }

        serializeJson(doc, *response);
        request->send(response);
    });

    // API: Reader Settings - POST
    AsyncCallbackJsonWebHandler* readerSettingsHandler = new AsyncCallbackJsonWebHandler("/api/settings/reader",
        [](AsyncWebServerRequest *request, JsonVariant &json) {
            // Merge into the existing config so one setting doesn't wipe the other.
            DynamicJsonDocument doc(768);
            doc["refreshFrequency"] = READER_FULL_REFRESH_INTERVAL_DEFAULT;
            doc["fontPx"] = ReaderFontSize::defaultPx();
            doc["pageTurn"] = "standard";
            doc["fontFamily"] = READER_FONT_FAMILY_DEFAULT;
            doc["showChapter"] = true;
            doc["showPageNumber"] = true;
            doc["showReadingPercentage"] = true;
            if (EbookFS.exists("/reader_config.json")) {
                File existing = EbookFS.open("/reader_config.json", "r");
                if (existing) {
                    DynamicJsonDocument savedDoc(768);
                    if (!deserializeJson(savedDoc, existing)) {
                        doc["fontPx"] = ReaderFontSize::fromConfig(savedDoc);
                        doc["pageTurn"] = ReaderFontSize::pageTurnKey(
                            ReaderFontSize::pageTurnFromKey(savedDoc["pageTurn"] | "standard"));
                        doc["refreshFrequency"] = savedDoc["refreshFrequency"] | READER_FULL_REFRESH_INTERVAL_DEFAULT;
                        doc["fontFamily"] = savedDoc["fontFamily"] | READER_FONT_FAMILY_DEFAULT;
                        doc["showChapter"] = savedDoc["showChapter"] | true;
                        doc["showPageNumber"] = savedDoc["showPageNumber"] | true;
                        doc["showReadingPercentage"] = savedDoc["showReadingPercentage"] | true;
                        doc["mangaRightToLeft"] = savedDoc["mangaRightToLeft"] | false;
                        doc["grayPages"] = savedDoc["grayPages"] | true;
                        doc["grayZoom"] = savedDoc["grayZoom"] | false;
                    }
                    existing.close();
                }
            }

            if (json.containsKey("refreshFrequency")) {
                doc["refreshFrequency"] = json["refreshFrequency"].as<int>();
            }
            // "fontPx" is the size in pixels; "fontSize" is the older choice of
            // three point sizes, still accepted.
            if (json.containsKey("fontPx") || json.containsKey("fontSize")) {
                const int px = json.containsKey("fontPx")
                                   ? ReaderFontSize::clampPx(json["fontPx"].as<int>())
                                   : ReaderFontSize::fromLegacyPt(json["fontSize"].as<int>());
                doc["fontPx"] = px;
                // Apply live from the main loop if a book is open.
                WebMgr::getInstance()._pendingReaderFontSize = px;
            }
            if (json.containsKey("fontFamily")) {
                const char* requestedFamily = json["fontFamily"] | READER_FONT_FAMILY_DEFAULT;
                bool useOpenSans = strcmp(requestedFamily, "openSans") == 0;
                doc["fontFamily"] = useOpenSans ? "openSans" : "native";
                WebMgr::getInstance()._pendingReaderFontFamily = useOpenSans ? 1 : 0;
            }
            if (json.containsKey("showChapter")) {
                doc["showChapter"] = json["showChapter"].as<bool>();
            }
            if (json.containsKey("showPageNumber")) {
                doc["showPageNumber"] = json["showPageNumber"].as<bool>();
            }
            if (json.containsKey("showReadingPercentage")) {
                doc["showReadingPercentage"] = json["showReadingPercentage"].as<bool>();
            }
            if (json.containsKey("mangaRightToLeft")) {
                doc["mangaRightToLeft"] = json["mangaRightToLeft"].as<bool>();
            }
            if (json.containsKey("grayPages")) {
                doc["grayPages"] = json["grayPages"].as<bool>();
            }
            if (json.containsKey("grayZoom")) {
                doc["grayZoom"] = json["grayZoom"].as<bool>();
            }
            if (json.containsKey("pageTurn")) {
                const uint8_t style = ReaderFontSize::pageTurnFromKey(json["pageTurn"] | "standard");
                doc["pageTurn"] = ReaderFontSize::pageTurnKey(style);
                WebMgr::getInstance()._pendingReaderPageTurn = style;
            }

            // Save to EbookFS (primary storage - persists through OTA)
            File file = EbookFS.open("/reader_config.json", FILE_WRITE);
            if (file) {
                serializeJson(doc, file);
                file.close();
                Serial.printf("Saved reader settings: refreshFrequency=%d, fontPx=%d, fontFamily=%s\n",
                             doc["refreshFrequency"].as<int>(), doc["fontPx"].as<int>(),
                             doc["fontFamily"].as<const char*>());
                request->send(200, "application/json", "{\"status\":\"ok\"}");
            } else {
                request->send(500, "application/json", "{\"status\":\"error\",\"message\":\"Failed to save\"}");
            }
        }
    );
    server->addHandler(readerSettingsHandler);

    // API: Display Settings (orientation) - GET
    server->on("/api/settings/display", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(128);

        int rotation = 3;  // Default: buttons on the right
        if (EbookFS.exists("/display_config.json")) {
            File file = EbookFS.open("/display_config.json", "r");
            if (file) {
                DynamicJsonDocument savedDoc(128);
                if (!deserializeJson(savedDoc, file)) {
                    rotation = savedDoc["rotation"] | 3;
                }
                file.close();
            }
        }
        doc["rotation"] = rotation;

        serializeJson(doc, *response);
        request->send(response);
    });

    // API: Display Settings (orientation) - POST. Applies OS-wide; persisted on
    // EbookFS so it survives OTA updates.
    AsyncCallbackJsonWebHandler* displaySettingsHandler = new AsyncCallbackJsonWebHandler("/api/settings/display",
        [](AsyncWebServerRequest *request, JsonVariant &json) {
            int rotation = json["rotation"] | 3;
            if (rotation != 1 && rotation != 3) rotation = 3;  // Portrait orientations only

            DynamicJsonDocument doc(128);
            doc["rotation"] = rotation;

            File file = EbookFS.open("/display_config.json", FILE_WRITE);
            if (file) {
                serializeJson(doc, file);
                file.close();
                // Apply from the main loop (never rotate/draw on the async task).
                WebMgr::getInstance()._pendingRotation = rotation;
                Serial.printf("Saved display settings: rotation=%d\n", rotation);
                request->send(200, "application/json", "{\"status\":\"ok\"}");
            } else {
                request->send(500, "application/json", "{\"status\":\"error\",\"message\":\"Failed to save\"}");
            }
        }
    );
    server->addHandler(displaySettingsHandler);

    // API: Optional apps. Saving restarts InkDeck, which registers its apps at
    // boot; with none the library becomes the home screen.
    server->on("/api/apps", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(256);
        AppSelection& apps = AppSelection::getInstance();
        doc["todo"] = apps.enabled(AppSelection::TODO);
        doc["klipper"] = apps.enabled(AppSelection::KLIPPER);
        doc["inkade"] = BOOK32_HAS_INKBOY && apps.enabled(AppSelection::INKADE);
        doc["inkadeAvailable"] = bool(BOOK32_HAS_INKBOY);
        doc["music"] = BOOK32_HAS_MUSIC && apps.enabled(AppSelection::MUSIC);
        doc["musicAvailable"] = bool(BOOK32_HAS_MUSIC);
        serializeJson(doc, *response);
        request->send(response);
    });

    AsyncCallbackJsonWebHandler* appsHandler = new AsyncCallbackJsonWebHandler("/api/apps",
        [](AsyncWebServerRequest *request, JsonVariant &json) {
            uint8_t mask = 0;
            if (json["todo"] | false) mask |= AppSelection::TODO;
            if (json["klipper"] | false) mask |= AppSelection::KLIPPER;
            if (json["inkade"] | false) mask |= AppSelection::INKADE;
            if (json["music"] | false) mask |= AppSelection::MUSIC;
            if (!AppSelection::getInstance().save(mask)) {
                request->send(500, "application/json", "{\"status\":\"error\"}");
                return;
            }
            request->send(200, "application/json", "{\"status\":\"ok\"}");
            Serial.printf("Apps: saved 0x%02X from the web page; restarting\n", mask);
            xTaskCreate([](void*) {
                vTaskDelay(pdMS_TO_TICKS(1500));  // Let the reply reach the browser
                ESP.restart();
            }, "AppsRestart", 2048, nullptr, 1, nullptr);
        }
    );
    server->addHandler(appsHandler);

    // API: The owner's name on the bookshelf ("Ron's Bookshelf").
    server->on("/api/settings/shelf", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(128);
        doc["name"] = ShelfName::name();
        doc["maxLength"] = ShelfName::MAX_LENGTH;
        serializeJson(doc, *response);
        request->send(response);
    });

    AsyncCallbackJsonWebHandler* shelfHandler = new AsyncCallbackJsonWebHandler("/api/settings/shelf",
        [](AsyncWebServerRequest *request, JsonVariant &json) {
            if (!ShelfName::save(json["name"] | "")) {
                request->send(500, "application/json", "{\"status\":\"error\"}");
                return;
            }
            request->send(200, "application/json", "{\"status\":\"ok\"}");
        }
    );
    server->addHandler(shelfHandler);

    // API: Touch sounds. Unsupported hardware reports itself so the web UI can
    // hide the control instead of presenting a setting that cannot take effect.
    server->on("/api/settings/sound", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(128);
        SoundMgr& sound = SoundMgr::getInstance();
        doc["supported"] = sound.isSupported();
        doc["enabled"] = sound.isEnabled();
        serializeJson(doc, *response);
        request->send(response);
    });

    AsyncCallbackJsonWebHandler* soundSettingsHandler = new AsyncCallbackJsonWebHandler("/api/settings/sound",
        [](AsyncWebServerRequest *request, JsonVariant &json) {
            SoundMgr& sound = SoundMgr::getInstance();
            if (!sound.isSupported()) {
                request->send(400, "application/json", "{\"status\":\"unsupported\"}");
                return;
            }
            bool enabled = json["enabled"] | true;
            sound.setEnabled(enabled);
            request->send(200, "application/json", "{\"status\":\"ok\"}");
        }
    );
    server->addHandler(soundSettingsHandler);

#if BOOK32_PARALLEL_EPD
    server->on("/api/settings/lilygo", HTTP_GET, [](AsyncWebServerRequest* request) {
        auto& c = LilygoControls::instance();
        auto* response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(192);
        doc["brightness"] = c.brightness(); doc["front"] = int(c.frontAction()); doc["side"] = int(c.sideAction());
        serializeJson(doc, *response); request->send(response);
    });
    auto* lilygoSettingsHandler = new AsyncCallbackJsonWebHandler("/api/settings/lilygo",
        [](AsyncWebServerRequest* request, JsonVariant& json) {
            if (!json["brightness"].is<int>() || !json["front"].is<int>() || !json["side"].is<int>()) {
                request->send(400,"application/json","{\"status\":\"invalid\"}"); return;
            }
            int brightness = json["brightness"], front = json["front"], side = json["side"];
            if (brightness < 10 || brightness > 100 || front < 0 || front >= LilygoControls::ACTION_COUNT ||
                side < 0 || side >= LilygoControls::ACTION_COUNT) {
                request->send(400,"application/json","{\"status\":\"invalid\"}"); return;
            }
            // GPIO/LEDC updates happen in the main loop, never in this web task.
            bool ok = LilygoControls::instance().save(brightness,front,side);
            request->send(ok ? 200 : 500,"application/json",ok ? "{\"status\":\"ok\"}" : "{\"status\":\"save_failed\"}");
        });
    lilygoSettingsHandler->setMethod(HTTP_POST);
    server->addHandler(lilygoSettingsHandler);
#endif

#if BOOK32_HAS_TOUCH
    // Test hook: the picture as it is drawn now (the display's canvas), as a
    // PBM image: unrotated (the X-Rotation header says how the page is
    // turned), and 1 = white, the reverse of PBM's own meaning.
    server->on("/api/screen.pbm", HTTP_GET, [](AsyncWebServerRequest* request) {
        Book32Display& display = DisplayMgr::getInstance().getDisplay();
        const uint8_t* bits = display.getBuffer();
        if (!bits) { request->send(503, "text/plain", "no canvas"); return; }
        const int rotation = display.getRotation();
        const int w = (rotation & 1) ? display.height() : display.width();
        const int h = (rotation & 1) ? display.width() : display.height();
        const String head = "P4\n" + String(w) + " " + String(h) + "\n";
        const size_t total = head.length() + size_t((w + 7) / 8) * h;
        AsyncWebServerResponse* response = request->beginResponse(
            "image/x-portable-bitmap", total, [head, bits, total](uint8_t* out, size_t room, size_t index) -> size_t {
                size_t n = 0;
                while (n < room && index + n < total) {
                    const size_t at = index + n;
                    if (at < head.length()) { out[n++] = head[at]; continue; }
                    const size_t chunk = std::min(room - n, total - at);
                    memcpy(out + n, bits + (at - head.length()), chunk);
                    n += chunk;
                }
                return n;
            });
        response->addHeader("X-Rotation", String(rotation));
        request->send(response);
    });
#endif

#if defined(BOARD_METALIO_EINK4_PLUS)
    // Metalio: light, touch feedback and what each key does. Saved here (NVS);
    // the main loop applies the light on its next pass.
    server->on("/api/settings/metalio", HTTP_GET, [](AsyncWebServerRequest* request) {
        const auto s = MetalioControls::instance().settings();
        auto* response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(2048);
        doc["brightness"] = s.brightness; doc["warmth"] = s.warmth;
        doc["volume"] = s.volume;            // games and music
        doc["touchVolume"] = s.touchVolume;  // the click on a touch
        doc["vibration"] = s.vibrate;  // 0 off, 1 light, 2 medium, 3 strong
        doc["vibrate"] = s.vibrate != 0;
        JsonArray keys = doc.createNestedArray("keys");
        JsonArray keyNames = doc.createNestedArray("keyNames");
        for (int k = 0; k < MetalioControls::KEY_COUNT; ++k) {
            keys.add(s.keys[k]);
            keyNames.add(MetalioControls::keyName(k));
        }
        JsonArray actions = doc.createNestedArray("actions");
        for (int a = 0; a < MetalioControls::ACTION_COUNT; ++a) actions.add(MetalioControls::actionName(a));
        serializeJson(doc, *response); request->send(response);
    });
    auto* metalioSettingsHandler = new AsyncCallbackJsonWebHandler("/api/settings/metalio",
        [](AsyncWebServerRequest* request, JsonVariant& json) {
            MetalioControls::Settings s = MetalioControls::instance().settings();
            if (json["brightness"].is<int>()) s.brightness = constrain(json["brightness"].as<int>(), 10, 100);
            if (json["warmth"].is<int>()) s.warmth = constrain(json["warmth"].as<int>(), 0, 100);
            if (json["volume"].is<int>()) s.volume = constrain(json["volume"].as<int>(), 0, 100);
            if (json["touchVolume"].is<int>()) s.touchVolume = constrain(json["touchVolume"].as<int>(), 0, 100);
            if (json["vibration"].is<int>())
                s.vibrate = constrain(json["vibration"].as<int>(), 0, MetalioControls::VIBRATE_COUNT - 1);
            else if (json["vibrate"].is<bool>())  // older pages: on = medium
                s.vibrate = json["vibrate"].as<bool>() ? MetalioControls::VIBRATE_MEDIUM : MetalioControls::VIBRATE_OFF;
            JsonArray keys = json["keys"].as<JsonArray>();
            if (!keys.isNull()) {
                if (keys.size() != MetalioControls::KEY_COUNT) {
                    request->send(400, "application/json", "{\"status\":\"invalid\"}"); return;
                }
                for (int k = 0; k < MetalioControls::KEY_COUNT; ++k) {
                    const int a = keys[k] | -1;
                    if (a < 0 || a >= MetalioControls::ACTION_COUNT) {
                        request->send(400, "application/json", "{\"status\":\"invalid\"}"); return;
                    }
                    s.keys[k] = a;
                }
            }
            const bool ok = MetalioControls::instance().save(s);
            request->send(ok ? 200 : 500, "application/json", ok ? "{\"status\":\"ok\"}" : "{\"status\":\"save_failed\"}");
        });
    metalioSettingsHandler->setMethod(HTTP_POST);
    server->addHandler(metalioSettingsHandler);
#endif

    // API: Reader Progress - GET
    server->on("/api/reader/progress", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(1024);

        doc["exists"] = false;
        doc["resumeOnBoot"] = false;

        if (EbookFS.exists(READER_PROGRESS_PATH)) {
            File file = EbookFS.open(READER_PROGRESS_PATH, "r");
            if (file) {
                DynamicJsonDocument savedDoc(4096);
                DeserializationError error = deserializeJson(savedDoc, file);
                file.close();

                if (!error) {
                    String lastBook = savedDoc["lastBook"] | "";
                    doc["exists"] = lastBook.length() > 0;
                    doc["lastBook"] = lastBook;
                    doc["displayName"] = lastBook.length() > 1 ? getOriginalFilename(lastBook.substring(1)) : "";
                    doc["resumeOnBoot"] = savedDoc["resumeOnBoot"] | false;

                    JsonObject books = savedDoc["books"].as<JsonObject>();
                    if (!books.isNull() && books.containsKey(lastBook)) {
                        JsonObject progress = books[lastBook];
                        doc["chapter"] = progress["chapter"] | 0;
                        doc["page"] = progress["globalPage"] | 1;
                    }
                }
            }
        }

        serializeJson(doc, *response);
        request->send(response);
    });

    // API: Reader Progress - DELETE
    server->on("/api/reader/progress", HTTP_DELETE, [](AsyncWebServerRequest *request) {
        if (EbookFS.exists(READER_PROGRESS_PATH)) {
            if (!EbookFS.remove(READER_PROGRESS_PATH)) {
                request->send(500, "application/json", "{\"status\":\"error\",\"message\":\"Failed to reset progress\"}");
                return;
            }
        }
        request->send(200, "application/json", "{\"status\":\"ok\"}");
    });

    // API: Klipper Settings - GET
    server->on("/api/settings/klipper", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(256);

        // Try to load existing settings from EbookFS
        if (EbookFS.exists("/klipper_config.json")) {
            File file = EbookFS.open("/klipper_config.json", "r");
            if (file) {
                DynamicJsonDocument savedDoc(256);
                if (!deserializeJson(savedDoc, file)) {
                    doc["fullRefreshInterval"] = savedDoc["fullRefreshInterval"] | 5;
                    doc["statusUpdateInterval"] = savedDoc["statusUpdateInterval"] | 30;
                } else {
                    doc["fullRefreshInterval"] = 5;
                    doc["statusUpdateInterval"] = 30;
                }
                file.close();
            } else {
                doc["fullRefreshInterval"] = 5;
                doc["statusUpdateInterval"] = 30;
            }
        } else {
            doc["fullRefreshInterval"] = 5;  // Default: 5 minutes
            doc["statusUpdateInterval"] = 30;  // Default: 30 seconds
        }

        serializeJson(doc, *response);
        request->send(response);
    });

    // API: Klipper Settings - POST
    AsyncCallbackJsonWebHandler* klipperSettingsHandler = new AsyncCallbackJsonWebHandler("/api/settings/klipper",
        [](AsyncWebServerRequest *request, JsonVariant &json) {
            DynamicJsonDocument doc(256);

            if (json.containsKey("fullRefreshInterval")) {
                doc["fullRefreshInterval"] = json["fullRefreshInterval"].as<int>();
            }
            if (json.containsKey("statusUpdateInterval")) {
                doc["statusUpdateInterval"] = json["statusUpdateInterval"].as<int>();
            }

            // Save to EbookFS (persists through OTA updates)
            File file = EbookFS.open("/klipper_config.json", FILE_WRITE);
            if (file) {
                serializeJson(doc, file);
                file.close();
                Serial.printf("Saved Klipper settings: fullRefreshInterval=%d min, statusUpdateInterval=%d sec\n",
                             doc["fullRefreshInterval"].as<int>(), doc["statusUpdateInterval"].as<int>());
                request->send(200, "application/json", "{\"status\":\"ok\"}");
            } else {
                request->send(500, "application/json", "{\"status\":\"error\",\"message\":\"Failed to save\"}");
            }
        }
    );
    server->addHandler(klipperSettingsHandler);

    // API: Sleep Settings - GET
    server->on("/api/settings/sleep", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(512);
        doc["defaultSleepMessage"] = SLEEP_MESSAGE_DEFAULT;
        doc["sleepScreen"] = "cover";  // default; replaced by the saved choice below

        // Try to load existing settings from EbookFS
        if (EbookFS.exists("/sleep_config.json")) {
            File file = EbookFS.open("/sleep_config.json", "r");
            if (file) {
                DynamicJsonDocument savedDoc(512);
                if (!deserializeJson(savedDoc, file)) {
                    doc["sleepTimeout"] = savedDoc.containsKey("sleepTimeout") ? savedDoc["sleepTimeout"].as<int>() : SLEEP_TIMEOUT_DEFAULT_MINUTES;
                    const char* savedMessage = savedDoc["sleepMessage"] | SLEEP_MESSAGE_DEFAULT;
                    doc["sleepMessage"] = sleepMessageNeedsMigration(savedDoc["configVersion"] | 1, savedMessage)
                                               ? SLEEP_MESSAGE_DEFAULT : savedMessage;
                    doc["sleepScreen"] = sleepScreenName(sleepScreenFromName(savedDoc["sleepScreen"] | "cover"));
                } else {
                    doc["sleepTimeout"] = SLEEP_TIMEOUT_DEFAULT_MINUTES;
                    doc["sleepMessage"] = SLEEP_MESSAGE_DEFAULT;
                }
                file.close();
            } else {
                doc["sleepTimeout"] = SLEEP_TIMEOUT_DEFAULT_MINUTES;
                doc["sleepMessage"] = SLEEP_MESSAGE_DEFAULT;
            }
        } else {
            doc["sleepTimeout"] = SLEEP_TIMEOUT_DEFAULT_MINUTES;
            doc["sleepMessage"] = SLEEP_MESSAGE_DEFAULT;
        }

        serializeJson(doc, *response);
        request->send(response);
    });

    // API: Sleep Settings - POST
    AsyncCallbackJsonWebHandler* sleepSettingsHandler = new AsyncCallbackJsonWebHandler("/api/settings/sleep",
        [](AsyncWebServerRequest *request, JsonVariant &json) {
            // Merge into the saved settings so a partial save (or an older
            // cached page) never drops a setting it does not know about.
            DynamicJsonDocument doc(512);
            if (EbookFS.exists("/sleep_config.json")) {
                File existing = EbookFS.open("/sleep_config.json", "r");
                if (existing) { deserializeJson(doc, existing); existing.close(); }
            }
            doc["configVersion"] = SLEEP_CONFIG_VERSION;

            if (json.containsKey("sleepScreen")) {
                doc["sleepScreen"] = sleepScreenName(sleepScreenFromName(json["sleepScreen"] | "cover"));
            }
            if (json.containsKey("sleepTimeout")) {
                doc["sleepTimeout"] = json["sleepTimeout"].as<int>();
            }
            if (json.containsKey("sleepMessage")) {
                doc["sleepMessage"] = json["sleepMessage"].as<String>();
            }

            // Save to EbookFS (persists through OTA updates)
            File file = EbookFS.open("/sleep_config.json", FILE_WRITE);
            if (file) {
                serializeJson(doc, file);
                file.close();
                Serial.printf("Saved sleep settings: timeout=%d min, message=%s\n",
                             doc["sleepTimeout"].as<int>(), doc["sleepMessage"].as<String>().c_str());

                // Notify BatteryMgr to reload settings
                BatteryMgr::getInstance().loadSleepSettings();

                request->send(200, "application/json", "{\"status\":\"ok\"}");
            } else {
                request->send(500, "application/json", "{\"status\":\"error\",\"message\":\"Failed to save\"}");
            }
        }
    );
    server->addHandler(sleepSettingsHandler);

    // API: Bluetooth gamepad - status, scan results
    server->on("/api/gamepad", HTTP_GET, [](AsyncWebServerRequest *request) {
        GamepadMgr& pad = GamepadMgr::getInstance();
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(4096);
        doc["state"] = pad.stateName();
        doc["name"] = pad.savedName();
        doc["address"] = pad.savedAddress();
        doc["battery"] = pad.battery();
        doc["buttons"] = pad.buttons();
        doc["raw"] = pad.rawButtons();
        JsonArray found = doc.createNestedArray("found");
        for (const GamepadMgr::Found& f : pad.found()) {
            JsonObject o = found.createNestedObject();
            o["name"] = f.name;
            o["address"] = f.address;
            o["type"] = f.addressType;
            o["rssi"] = f.rssi;
            o["gamepad"] = f.gamepad;
        }
        serializeJson(doc, *response);
        request->send(response);
    });
    server->on("/api/gamepad/scan", HTTP_POST, [](AsyncWebServerRequest *request) {
        GamepadMgr::getInstance().scan(10);
        request->send(200, "application/json", "{\"status\":\"scanning\"}");
    });
    server->on("/api/gamepad/forget", HTTP_POST, [](AsyncWebServerRequest *request) {
        GamepadMgr::getInstance().forget();
        request->send(200, "application/json", "{\"status\":\"ok\"}");
    });
    AsyncCallbackJsonWebHandler* gamepadPairHandler = new AsyncCallbackJsonWebHandler("/api/gamepad/pair",
        [](AsyncWebServerRequest *request, JsonVariant &json) {
            const String address = json["address"] | "";
            if (address.length() < 17) {
                request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Missing address\"}");
                return;
            }
            GamepadMgr::getInstance().pair(address, json["type"] | 0, json["name"] | "");
            request->send(200, "application/json", "{\"status\":\"ok\"}");
        }
    );
    server->addHandler(gamepadPairHandler);

    // API: Switch to app by name
    server->on("/api/app/switch", HTTP_GET, [](AsyncWebServerRequest *request) {
        if (!request->hasParam("name")) {
            request->send(400, "application/json", "{\"error\":\"App name required\"}");
            return;
        }

        String appName = request->getParam("name")->value();
        AppMgr& appMgr = AppMgr::getInstance();

        int appIndex = -1;
        int idx = 0;
        for (auto* app : appMgr.getApps()) {
            if (appName.equalsIgnoreCase(app->getName())) {
                appIndex = idx;
                break;
            }
            idx++;
        }

        if (appIndex >= 0) {
            appMgr.switchTo(appIndex);
            request->send(200, "application/json", "{\"status\":\"ok\"}");
            Serial.printf("Switched to app: %s\n", appName.c_str());
        } else {
            request->send(404, "application/json", "{\"error\":\"App not found\"}");
        }
    });

    // === TODO API ENDPOINTS ===

    // Helper to get AppTodo instance
    auto getTodoApp = []() -> AppTodo* {
        AppMgr& appMgr = AppMgr::getInstance();
        for (auto* app : appMgr.getApps()) {
            if (strcmp(app->getName(), "Todo") == 0) {
                return static_cast<AppTodo*>(app);
            }
        }
        return nullptr;
    };

    // GET /api/todos - List all todos
    server->on("/api/todos", HTTP_GET, [getTodoApp](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(4096);
        JsonArray arr = doc.createNestedArray("todos");

        AppTodo* todoApp = getTodoApp();
        if (todoApp) {
            for (const auto& item : todoApp->getTodos()) {
                JsonObject obj = arr.createNestedObject();
                obj["id"] = item.id;
                obj["text"] = item.text;
                obj["completed"] = item.completed;
            }
        }

        serializeJson(doc, *response);
        request->send(response);
    });

    // NOTE: Register more specific routes FIRST to avoid prefix matching issues

    // POST /api/todos/toggle - Toggle a todo's completed status
    AsyncCallbackJsonWebHandler* toggleTodoHandler = new AsyncCallbackJsonWebHandler("/api/todos/toggle",
        [getTodoApp](AsyncWebServerRequest *request, JsonVariant &json) {
            AppTodo* todoApp = getTodoApp();
            if (!todoApp) {
                request->send(500, "application/json", "{\"error\":\"Todo app not found\"}");
                return;
            }

            int id = json["id"] | -1;
            if (id < 0) {
                request->send(400, "application/json", "{\"error\":\"Valid ID is required\"}");
                return;
            }

            todoApp->toggleTodo(id);
            request->send(200, "application/json", "{\"status\":\"ok\"}");
        }
    );
    server->addHandler(toggleTodoHandler);

    // POST /api/todos/edit - Edit a todo's text
    AsyncCallbackJsonWebHandler* editTodoHandler = new AsyncCallbackJsonWebHandler("/api/todos/edit",
        [getTodoApp](AsyncWebServerRequest *request, JsonVariant &json) {
            AppTodo* todoApp = getTodoApp();
            if (!todoApp) {
                request->send(500, "application/json", "{\"error\":\"Todo app not found\"}");
                return;
            }

            int id = json["id"] | -1;
            String text = json["text"].as<String>();
            if (id < 0 || text.length() == 0) {
                request->send(400, "application/json", "{\"error\":\"Valid ID and text are required\"}");
                return;
            }

            todoApp->editTodo(id, text);
            request->send(200, "application/json", "{\"status\":\"ok\"}");
        }
    );
    server->addHandler(editTodoHandler);

    // POST /api/todos/add - Add a new todo (use specific path to avoid conflicts)
    AsyncCallbackJsonWebHandler* addTodoHandler = new AsyncCallbackJsonWebHandler("/api/todos/add",
        [getTodoApp](AsyncWebServerRequest *request, JsonVariant &json) {
            AppTodo* todoApp = getTodoApp();
            if (!todoApp) {
                request->send(500, "application/json", "{\"error\":\"Todo app not found\"}");
                return;
            }

            String text = json["text"].as<String>();
            if (text.length() == 0) {
                request->send(400, "application/json", "{\"error\":\"Text is required\"}");
                return;
            }

            todoApp->addTodo(text);
            request->send(200, "application/json", "{\"status\":\"ok\"}");
        }
    );
    server->addHandler(addTodoHandler);

    // DELETE /api/todos - Delete a todo
    server->on("/api/todos/delete", HTTP_DELETE, [getTodoApp](AsyncWebServerRequest *request) {
        AppTodo* todoApp = getTodoApp();
        if (!todoApp) {
            request->send(500, "application/json", "{\"error\":\"Todo app not found\"}");
            return;
        }

        if (!request->hasParam("id")) {
            request->send(400, "application/json", "{\"error\":\"ID parameter is required\"}");
            return;
        }

        int id = request->getParam("id")->value().toInt();
        todoApp->deleteTodo(id);
        request->send(200, "application/json", "{\"status\":\"ok\"}");
    });

    // === WIFI / HOTSPOT API ENDPOINTS ===

    // API: WiFi status - station connection + hotspot (AP) state
    server->on("/api/wifi/status", HTTP_GET, [](AsyncWebServerRequest *request) {
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(512);

        bool sta = WiFi.status() == WL_CONNECTED;
        doc["sta_connected"] = sta;
        doc["sta_ssid"] = sta ? WiFi.SSID() : String("");
        doc["sta_ip"] = sta ? WiFi.localIP().toString() : String("");
        doc["rssi"] = sta ? WiFi.RSSI() : 0;

        wifi_mode_t mode = WiFi.getMode();
        bool ap = (mode == WIFI_AP || mode == WIFI_AP_STA);
        doc["ap_active"] = ap;
        doc["ap_ssid"] = ap ? WiFi.softAPSSID() : String("");
        doc["ap_ip"] = ap ? WiFi.softAPIP().toString() : String("");

        serializeJson(doc, *response);
        request->send(response);
    });

    // API: WiFi scan - async so async_tcp keeps running. First call kicks off a
    // scan and returns 202; the client polls until results are ready.
    server->on("/api/wifi/scan", HTTP_GET, [](AsyncWebServerRequest *request) {
        int n = WiFi.scanComplete();
        if (n == WIFI_SCAN_RUNNING) {
            request->send(202, "application/json", "{\"status\":\"scanning\"}");
            return;
        }
        if (n == WIFI_SCAN_FAILED) {
            WiFi.scanNetworks(true);  // start async scan
            request->send(202, "application/json", "{\"status\":\"scanning\"}");
            return;
        }

        // n >= 0: results available
        AsyncResponseStream *response = request->beginResponseStream("application/json");
        DynamicJsonDocument doc(4096);
        JsonArray arr = doc.createNestedArray("networks");
        for (int i = 0; i < n && i < 20; i++) {
            JsonObject net = arr.createNestedObject();
            net["ssid"] = WiFi.SSID(i);
            net["rssi"] = WiFi.RSSI(i);
            net["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
        }
        serializeJson(doc, *response);
        request->send(response);
        WiFi.scanDelete();
    });

    // API: WiFi connect - join a network. Credentials persist to NVS so the
    // device reconnects automatically on the next boot.
    AsyncCallbackJsonWebHandler* wifiConnectHandler = new AsyncCallbackJsonWebHandler("/api/wifi/connect",
        [](AsyncWebServerRequest *request, JsonVariant &json) {
            String ssid = json["ssid"].as<String>();
            String password = json["password"] | "";

            if (ssid.length() == 0) {
                request->send(400, "application/json", "{\"error\":\"SSID is required\"}");
                return;
            }

            // Keep the AP up (AP_STA) so the phone stays connected to the page
            // while the station connection is attempted.
            wifi_mode_t mode = WiFi.getMode();
            if (mode == WIFI_AP) GamepadMgr::wifiMode(WIFI_AP_STA);
            else if (mode == WIFI_OFF || GamepadMgr::wifiParked()) GamepadMgr::wifiMode(WIFI_STA);

            Serial.printf("WiFi connect requested via web: %s\n", ssid.c_str());
            WiFi.begin(ssid.c_str(), password.c_str());

            request->send(200, "application/json", "{\"status\":\"connecting\"}");
        }
    );
    server->addHandler(wifiConnectHandler);

    // Static Files - serve from SystemFS first (where OTA filesystem updates go)
    // Fall back to EbookFS if not found
    if (SystemFS.exists("/index.html")) {
        Serial.println("Serving web UI from SystemFS");
        server->serveStatic("/", SystemFS, "/").setDefaultFile("index.html");
    } else if (EbookFS.exists("/index.html")) {
        Serial.println("Serving web UI from EbookFS");
        server->serveStatic("/", EbookFS, "/").setDefaultFile("index.html");
    } else {
        Serial.println("WARNING: No index.html found on either filesystem!");
    }
}
