#pragma once
#include "GameCore.h"
#include "RomFormat.h"
#ifdef __cplusplus
extern "C" {
#endif
bool inkConsoleOpen(InkSystem system,uint8_t* rom,size_t bytes,InkRomRead read,void* context);
void inkConsoleClose(void);
bool inkConsoleFrame(uint16_t buttons,uint8_t* shades);
bool inkConsoleFrameHidden(uint16_t buttons,uint8_t* shades);
bool inkConsoleImage(uint8_t* shades);
bool inkConsoleRestart(void);
uint8_t* inkConsoleRam(size_t* size);
bool inkConsoleDirty(void);
void inkConsoleSaved(void);
bool inkConsoleHasRtc(void);
bool inkConsoleRtcExport(uint8_t* state);
bool inkConsoleRtcImport(const uint8_t* state);
const char* inkConsoleError(void);
const char* inkConsoleName(void);
InkSystem inkConsoleSystem(void);
unsigned inkConsolePeriod(void);
size_t inkConsoleStateSize(void);
bool inkConsoleStateExport(void* data,size_t bytes);
bool inkConsoleStateImport(const void* data,size_t bytes);
// Game Boy / NES: the sound of the frame just run (mono, *rate Hz), borrowed
// until the next frame; NULL for Arduboy (its tone is inkArduboyToneHz()).
// Call once after each frame, under the core lock.
const int16_t* inkConsoleAudio(size_t* frames,unsigned* rate);
#ifdef __cplusplus
}
#endif
