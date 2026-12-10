#if defined(BOARD_LILYGO_T5S3_PRO) || defined(BOARD_SEEED_STICKY) || defined(BOARD_METALIO_EINK4_PLUS)
#include "ConsoleCore.h"
#include "NesCore.h"
#include "arduboy/ArduboyCore.h"
static InkSystem activeSystem=INK_SYSTEM_NONE;
static const char* fallback="No game loaded";
static bool dirty;
void inkConsoleClose(void){
    if(activeSystem==INK_SYSTEM_GB)inkGameClose();
    else if(activeSystem==INK_SYSTEM_NES)inkNesCloseGame();
    else if(activeSystem==INK_SYSTEM_ARDUBOY)inkArduboyClose();
    activeSystem=INK_SYSTEM_NONE;dirty=false;
}
bool inkConsoleOpen(InkSystem selected,uint8_t* rom,size_t bytes,InkRomRead read,void* context){
    inkConsoleClose();activeSystem=selected;dirty=false;
    if(activeSystem==INK_SYSTEM_GB)return inkGameOpenBanked(rom,bytes,read,context);
    // Built in: no `rom`, and `bytes` is the game's index (inkArduboyFind).
    // An uploaded .hex game comes as the file's text in `rom`.
    if(activeSystem==INK_SYSTEM_ARDUBOY){if(rom?inkArduboyOpenHex(rom,bytes):inkArduboyOpen(bytes))return true;activeSystem=INK_SYSTEM_NONE;fallback=inkArduboyError();return false;}
    if(read){fallback="This core requires a resident ROM";return false;}
    if(activeSystem==INK_SYSTEM_NES)return inkNesOpenGame(rom,bytes);
    activeSystem=INK_SYSTEM_NONE;fallback="Unsupported ROM format";return false;
}
bool inkConsoleFrame(uint16_t buttons,uint8_t* shades){
    dirty=true;
    if(activeSystem==INK_SYSTEM_ARDUBOY)return inkArduboyFrame(buttons,shades);
    if(activeSystem==INK_SYSTEM_GB)return inkGameFrame((uint8_t)buttons,shades);
    if(activeSystem==INK_SYSTEM_NES)return inkNesFrame(buttons,shades);
    return false;
}
// A frame the screen will not show: the game runs, nothing is drawn for Inkade.
bool inkConsoleFrameHidden(uint16_t buttons,uint8_t* shades){
    dirty=true;
    if(activeSystem==INK_SYSTEM_ARDUBOY)return inkArduboyFrame(buttons,NULL);
    if(activeSystem==INK_SYSTEM_GB)return inkGameFrameHidden((uint8_t)buttons);
    if(activeSystem==INK_SYSTEM_NES)return inkNesFrameHidden(buttons);
    return false;
}
bool inkConsoleImage(uint8_t* shades){
    if(activeSystem==INK_SYSTEM_ARDUBOY)return inkArduboyImage(shades);
    if(activeSystem==INK_SYSTEM_GB)return inkGameImage(shades);
    if(activeSystem==INK_SYSTEM_NES)return inkNesImage(shades);
    return false;
}
bool inkConsoleRestart(void){
    if(activeSystem==INK_SYSTEM_GB)return inkGameRestart();
    if(activeSystem==INK_SYSTEM_NES)return inkNesRestart();
    return false;
}
uint8_t* inkConsoleRam(size_t* bytes){
    if(activeSystem==INK_SYSTEM_ARDUBOY)return inkArduboyRam(bytes);
    if(activeSystem==INK_SYSTEM_GB)return inkGameRam(bytes);
    if(activeSystem==INK_SYSTEM_NES)return inkNesRam(bytes);
    *bytes=0;return NULL;
}
bool inkConsoleDirty(void){return activeSystem==INK_SYSTEM_GB?inkGameDirty():dirty;}
void inkConsoleSaved(void){if(activeSystem==INK_SYSTEM_GB)inkGameSaved();dirty=false;}
bool inkConsoleHasRtc(void){return activeSystem==INK_SYSTEM_GB&&inkGameHasRtc();}
bool inkConsoleRtcExport(uint8_t* s){return activeSystem==INK_SYSTEM_GB&&inkGameRtcExport(s);}
bool inkConsoleRtcImport(const uint8_t* s){return activeSystem==INK_SYSTEM_GB&&inkGameRtcImport(s);}
const char* inkConsoleError(void){return activeSystem==INK_SYSTEM_GB?inkGameError():activeSystem==INK_SYSTEM_NES?inkNesError():fallback;}
const char* inkConsoleName(void){
    if(activeSystem==INK_SYSTEM_ARDUBOY)return inkArduboyName();
    return activeSystem==INK_SYSTEM_GB?(inkGameIsColor()?"CrankBoy / GBC":"CrankBoy / GB"):activeSystem==INK_SYSTEM_NES?"Nofrendo / NES":"No game loaded";}
InkSystem inkConsoleSystem(void){return activeSystem;}
unsigned inkConsolePeriod(void){
    if(activeSystem==INK_SYSTEM_ARDUBOY)return inkArduboyPeriod();
    return activeSystem==INK_SYSTEM_NES?inkNesPeriod():16743;}
size_t inkConsoleStateSize(void){return activeSystem==INK_SYSTEM_GB?inkGameStateSize():activeSystem==INK_SYSTEM_NES?inkNesStateSize():0;}
bool inkConsoleStateExport(void* data,size_t bytes){return activeSystem==INK_SYSTEM_GB?inkGameStateExport(data,bytes):activeSystem==INK_SYSTEM_NES&&inkNesStateExport(data,bytes);}
const int16_t* inkConsoleAudio(size_t* frames,unsigned* rate){
    *frames=0;*rate=0;
    if(activeSystem==INK_SYSTEM_GB)return inkGameAudio(frames,rate);
    if(activeSystem==INK_SYSTEM_NES)return inkNesAudio(frames,rate);
    return NULL;
}
bool inkConsoleStateImport(const void* data,size_t bytes){return activeSystem==INK_SYSTEM_GB?inkGameStateImport(data,bytes):activeSystem==INK_SYSTEM_NES&&inkNesStateImport(data,bytes);}
#endif
