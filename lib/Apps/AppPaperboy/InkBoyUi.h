#pragma once
#include <Adafruit_GFX.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBoldOblique18pt7b.h>
#include "GameViewport.h"
#include "NesViewport.h"
#include "Config.h"
#include "RomFormat.h"

// Shared drawing + hit geometry. Static decoration is painted only on entry /
// resume; the video driver touches only the system's game window.
namespace InkBoyUi {
#if INKADE_INKBOY_VIDEO
// 480x800 portrait: the 320x288 game window sits in a bezel at the top and
// the controls fill the lower half.
constexpr int DPAD_X = 110, DPAD_Y = 520, DPAD_HALF = 78, DPAD_ARM = 26;
constexpr int A_X = 400, A_Y = 482, B_X = 306, B_Y = 528, AB_RADIUS = 38;
constexpr int SELECT_X = 160, START_X = 255, SMALL_Y = 652;
constexpr int SMALL_LENGTH = 74, SMALL_HEIGHT = 24;
constexpr int BEZEL_X = 60, BEZEL_Y = 48, BEZEL_W = 360, BEZEL_H = 320;
constexpr int TITLE_X = 110, TITLE_Y = 384;
constexpr int GRILLE_X = 330, GRILLE_Y = 630, GRILLE_STEP_X = 22, GRILLE_STEP_Y = 9;
constexpr int GRILLE_DX = 32, GRILLE_DY = 58;
constexpr int HINT_X = 240, HINT_Y = 772;
constexpr int SMALL_SPAN_X = 50, SMALL_SPAN_Y = 34, SMALL_LABEL_DX = 12, SMALL_LABEL_DY = 33;
constexpr int NES_BEZEL_X = 0, NES_BEZEL_Y = 44, NES_BEZEL_W = 524, NES_BEZEL_H = 500, NES_TITLE_Y = 550;
constexpr int NES_CONTROL_OFFSET = 12;
#elif defined(BOARD_METALIO_EINK4_PLUS)
// 668x1200 portrait: the game window (GameViewport / NesViewport) centered at
// the top, larger controls spread over the lower half.
constexpr int DPAD_X = 150, DPAD_Y = 790, DPAD_HALF = 112, DPAD_ARM = 37;
constexpr int A_X = 565, A_Y = 740, B_X = 430, B_Y = 805, AB_RADIUS = 55;
constexpr int SELECT_X = 222, START_X = 362, SMALL_Y = 990;
constexpr int SMALL_LENGTH = 104, SMALL_HEIGHT = 33;
constexpr int SMALL_SPAN_X = 66, SMALL_SPAN_Y = 44, SMALL_LABEL_DX = 16, SMALL_LABEL_DY = 46;
constexpr int BEZEL_X = 74, BEZEL_Y = 68, BEZEL_W = 520, BEZEL_H = 474;
constexpr int TITLE_X = 170, TITLE_Y = 562;
constexpr int GRILLE_X = 450, GRILLE_Y = 1030, GRILLE_STEP_X = 30, GRILLE_STEP_Y = 13;
constexpr int GRILLE_DX = 46, GRILLE_DY = 84;
constexpr int HINT_X = 334, HINT_Y = 1166;
constexpr int NES_BEZEL_X = 58, NES_BEZEL_Y = 56, NES_BEZEL_W = 552, NES_BEZEL_H = 512, NES_TITLE_Y = 582;
constexpr int NES_CONTROL_OFFSET = 0;
#else
constexpr int DPAD_X = 120, DPAD_Y = 674, DPAD_HALF = 88, DPAD_ARM = 29;
constexpr int A_X = 443, A_Y = 630, B_X = 338, B_Y = 681, AB_RADIUS = 43;
constexpr int SELECT_X = 174, START_X = 285, SMALL_Y = 810;
constexpr int SMALL_LENGTH = 82, SMALL_HEIGHT = 26;
constexpr int BEZEL_X = 10, BEZEL_Y = 60, BEZEL_W = 504, BEZEL_H = 466;
constexpr int TITLE_X = 103, TITLE_Y = 540;
constexpr int GRILLE_X = 355, GRILLE_Y = 838, GRILLE_STEP_X = 24, GRILLE_STEP_Y = 10;
constexpr int GRILLE_DX = 36, GRILLE_DY = 66;
constexpr int HINT_X = 262, HINT_Y = 926;
constexpr int SMALL_SPAN_X = 50, SMALL_SPAN_Y = 34, SMALL_LABEL_DX = 12, SMALL_LABEL_DY = 33;
constexpr int NES_BEZEL_X = 0, NES_BEZEL_Y = 44, NES_BEZEL_W = 524, NES_BEZEL_H = 500, NES_TITLE_Y = 550;
constexpr int NES_CONTROL_OFFSET = 12;
#endif
constexpr uint16_t BLACK = 0, WHITE = 1;
constexpr int controlOffset(InkSystem system) { return system==INK_SYSTEM_NES ? NES_CONTROL_OFFSET : 0; }

inline bool circleHit(int x, int y, int cx, int cy, int r) {
    return (x-cx)*(x-cx) + (y-cy)*(y-cy) <= r*r;
}
inline bool capsuleHit(int x, int y, int cx, int cy, int length, int height, int pad = 0) {
    // Inverse rotation, -25 degrees. Fixed point avoids per-pixel trig.
    int dx=x-cx, dy=y-cy;
    int u=(906*dx-423*dy)/1000, v=(423*dx+906*dy)/1000;
    int segment=(length-height)/2, r=height/2+pad;
    int end=u < -segment ? -segment : u > segment ? segment : u;
    return (u-end)*(u-end)+v*v <= r*r;
}
inline uint16_t buttonsAt(int x, int y,InkSystem system=INK_SYSTEM_GB) {
    uint16_t buttons=0;
    const int offset=controlOffset(system), padY=DPAD_Y+offset;
#if defined(BOARD_METALIO_EINK4_PLUS)
    // No touch controls: its touch chip reports one finger, so games are
    // played with a Bluetooth gamepad (and the volume keys as A / B).
    (void)x; (void)y; (void)padY;
    return buttons;
#endif
    // The full D-pad square intentionally supports diagonal combinations.
    if (x>=DPAD_X-DPAD_HALF && x<=DPAD_X+DPAD_HALF &&
        y>=padY-DPAD_HALF && y<=padY+DPAD_HALF) {
        if (x<DPAD_X-DPAD_ARM) buttons|=0x20;
        if (x>DPAD_X+DPAD_ARM) buttons|=0x10;
        if (y<padY-DPAD_ARM) buttons|=0x40;
        if (y>padY+DPAD_ARM) buttons|=0x80;
    }
    if (circleHit(x,y,A_X,A_Y+offset,AB_RADIUS+10)) buttons|=1;
    if (circleHit(x,y,B_X,B_Y+offset,AB_RADIUS+10)) buttons|=2;
    if (capsuleHit(x,y,SELECT_X,SMALL_Y+offset,SMALL_LENGTH,SMALL_HEIGHT,14)) buttons|=4;
    if (capsuleHit(x,y,START_X,SMALL_Y+offset,SMALL_LENGTH,SMALL_HEIGHT,14)) buttons|=8;
    return buttons;
}
inline uint16_t gray(int x, int y, int density) {
    static const uint8_t bayer[4][4]={{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};
    return bayer[y&3][x&3] < density ? BLACK : WHITE;
}
inline bool roundRectHit(int x,int y,int left,int top,int w,int h,int r) {
    if (x<left || x>=left+w || y<top || y>=top+h) return false;
    int cx=x<left+r ? left+r : x>=left+w-r ? left+w-r-1 : x;
    int cy=y<top+r ? top+r : y>=top+h-r ? top+h-r-1 : y;
    return circleHit(x,y,cx,cy,r);
}
inline void centeredText(Adafruit_GFX& d,const char* text,int cx,int top,const GFXfont* font,uint8_t size=1) {
    d.setFont(font); d.setTextSize(size); d.setTextColor(BLACK); d.setTextWrap(false);
    int16_t bx,by; uint16_t w,h;
    d.getTextBounds(text,0,0,&bx,&by,&w,&h);
    d.setCursor(cx-int(w)/2-bx,top-by); d.print(text);
    d.setFont(nullptr); d.setTextSize(1);
}
inline void slantedText(Adafruit_GFX& d,const char* text,int cx,int cy) {
    int width=int(strlen(text))*12;
    GFXcanvas1 glyph(width,16);
    if (!glyph.getBuffer()) { centeredText(d,text,cx,cy-8,nullptr,2); return; }
    glyph.fillScreen(WHITE); glyph.setTextColor(BLACK); glyph.setTextSize(2);
    glyph.setTextWrap(false); glyph.setCursor(0,0); glyph.print(text);
    for(int dy=-30;dy<=30;++dy) for(int dx=-width;dx<=width;++dx) {
        int u=(906*dx-423*dy)/1000+width/2, v=(423*dx+906*dy)/1000+8;
        if (u>=0 && u<width && v>=0 && v<16 && !glyph.getPixel(u,v))
            d.drawPixel(cx+dx,cy+dy,BLACK);
    }
}
inline void smallButton(Adafruit_GFX& d,int cx,const char* text,int offset=0) {
    const int cy=SMALL_Y+offset;
    for(int y=cy-SMALL_SPAN_Y;y<=cy+SMALL_SPAN_Y;++y) for(int x=cx-SMALL_SPAN_X;x<=cx+SMALL_SPAN_X;++x) {
        if (!capsuleHit(x,y,cx,cy,SMALL_LENGTH,SMALL_HEIGHT)) continue;
        bool inner=capsuleHit(x,y,cx,cy,SMALL_LENGTH-4,SMALL_HEIGHT-4);
        d.drawPixel(x,y,inner ? gray(x,y,8) : BLACK);
    }
    slantedText(d,text,cx+SMALL_LABEL_DX,cy+SMALL_LABEL_DY);
}
// Landscape (for a gamepad; Metalio 1200 x 668, LILYGO 944 x 524, Sticky
// 800 x 480): the game centered in its bezel, the title on the left, how to
// pause on the right.
inline void drawLandscape(Adafruit_GFX& d,InkSystem system,const char* systemName) {
    const bool nes=system==INK_SYSTEM_NES;
    const int gx=nes ? NesViewport::LX : GameViewport::LX, gy=nes ? NesViewport::LY : GameViewport::LY;
    const int gw=nes ? NesViewport::W : GameViewport::W, gh=nes ? NesViewport::H : GameViewport::H;
    const int bx=gx-28, by=gy-28, bw=gw+56, bh=gh+56;
    for(int y=by;y<by+bh;++y) for(int x=bx;x<bx+bw;++x) {
        if (!roundRectHit(x,y,bx,by,bw,bh,12)) continue;
        if (x>=gx && x<gx+gw && y>=gy && y<gy+gh) continue;
        d.drawPixel(x,y,gray(x,y,12));
    }
    d.drawRect(gx-1,gy-1,gw+2,gh+2,BLACK);
    // Text around the middle of the screen (the Metalio's 334).
    const int left=bx/2, right=(bx+bw+d.width())/2, mid=d.height()/2;
    centeredText(d,"Inkade",left,mid-44,&FreeSansBoldOblique18pt7b);
    centeredText(d,systemName,left,mid+11,nullptr,2);
    // Beside the Sticky's and LILYGO's game (about 200 px) the bold font is
    // too wide: the plain one there.
    const bool narrow=d.width()-(bx+bw)<260;
    centeredText(d,"Home on the",right,mid-84,narrow ? nullptr : &FreeSansBold12pt7b,narrow ? 2 : 1);
    centeredText(d,"gamepad pauses",right,narrow ? mid-60 : mid-52,narrow ? nullptr : &FreeSansBold12pt7b,narrow ? 2 : 1);
    centeredText(d,"Or tap outside",right,mid+16,nullptr,2);
    centeredText(d,"the game",right,mid+40,nullptr,2);
#if !INKADE_INKBOY_VIDEO  // the Sticky's drive needs no cleaning
    centeredText(d,"Tap the game",right,mid+96,nullptr,2);
    centeredText(d,"to clean it",right,mid+120,nullptr,2);
#endif
    d.setFont(nullptr); d.setTextSize(1); d.setTextWrap(true);
}
inline void draw(Adafruit_GFX& d,InkSystem system=INK_SYSTEM_GB) {
    using namespace GameViewport;
    const bool nes=system==INK_SYSTEM_NES;
    const int gx=nes ? NesViewport::X : X, gy=nes ? NesViewport::Y : Y;
    const int gw=nes ? NesViewport::W : W, gh=nes ? NesViewport::H : H;
    const int bx=nes ? NES_BEZEL_X : BEZEL_X, by=nes ? NES_BEZEL_Y : BEZEL_Y;
    const int bw=nes ? NES_BEZEL_W : BEZEL_W, bh=nes ? NES_BEZEL_H : BEZEL_H;
    const int offset=controlOffset(system), padY=DPAD_Y+offset;
    // Dark gray bezel: no gray-mode switch or additional video drive pulses.
    for(int y=by;y<by+bh;++y) for(int x=bx;x<bx+bw;++x) {
        if (!roundRectHit(x,y,bx,by,bw,bh,nes ? 4 : 12)) continue;
        if (x>=gx && x<gx+gw && y>=gy && y<gy+gh) continue;
        d.drawPixel(x,y,gray(x,y,12));
    }
    d.drawRect(gx-1,gy-1,gw+2,gh+2,BLACK);
    centeredText(d,"Inkade",TITLE_X,nes ? NES_TITLE_Y : TITLE_Y,&FreeSansBoldOblique18pt7b);
#if defined(BOARD_METALIO_EINK4_PLUS)
    // No touch controls here: a large pause target and how to play instead.
    (void)padY;
    {
        constexpr int PX = 84, PY = 660, PW = 500, PH = 190;
        d.drawRoundRect(PX, PY, PW, PH, 18, BLACK);
        d.drawRoundRect(PX+1, PY+1, PW-2, PH-2, 17, BLACK);
        d.drawRoundRect(PX+2, PY+2, PW-4, PH-4, 16, BLACK);
        centeredText(d, "Pause / saves", PX + PW/2, PY + 64, &FreeSansBoldOblique18pt7b);
        centeredText(d, "Tap here to pause", PX + PW/2, PY + 116, &FreeSansBold12pt7b);
        centeredText(d, "Play with a Bluetooth gamepad", 334, 930, &FreeSansBold12pt7b);
        centeredText(d, "Pair it in Settings > Buttons", 334, 975, nullptr, 2);
        centeredText(d, "Volume keys change the volume", 334, 1015, nullptr, 2);
        centeredText(d, "Tap the game to clean the screen", HINT_X, HINT_Y - 40, nullptr, 2);
    }
    d.setFont(nullptr); d.setTextSize(1); d.setTextWrap(true);
    return;
#endif
    d.fillRoundRect(DPAD_X-DPAD_HALF,padY-DPAD_ARM,2*DPAD_HALF+1,2*DPAD_ARM+1,5,BLACK);
    d.fillRoundRect(DPAD_X-DPAD_ARM,padY-DPAD_HALF,2*DPAD_ARM+1,2*DPAD_HALF+1,5,BLACK);
    d.fillCircle(A_X,A_Y+offset,AB_RADIUS,BLACK); d.fillCircle(B_X,B_Y+offset,AB_RADIUS,BLACK);
    centeredText(d,"A",A_X,A_Y+offset+AB_RADIUS+14,&FreeSansBold12pt7b);
    centeredText(d,"B",B_X,B_Y+offset+AB_RADIUS+14,&FreeSansBold12pt7b);
    smallButton(d,SELECT_X,"SELECT",offset);
    smallButton(d,START_X,"START",offset);
    // Decorative speaker grille, not a promise of audio on this hardware.
    for(int bar=0;bar<5;++bar) {
        int x=GRILLE_X+bar*GRILLE_STEP_X, y=GRILLE_Y-bar*GRILLE_STEP_Y;
        for(int offset=-2;offset<=2;++offset) d.drawLine(x+offset,y,x+GRILLE_DX+offset,y+GRILLE_DY,BLACK);
    }
    centeredText(d,"Tap game screen to refresh",HINT_X,HINT_Y,nullptr,1);
    d.setFont(nullptr); d.setTextSize(1); d.setTextWrap(true);
}
}
