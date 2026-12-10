// ATmega32U4 emulator for Arduboy .hex games (see AvrCore.h). Hardware
// behavior follows the ATmega32U4 datasheet and the SSD1306 datasheet, with
// Ardens (github.com/tiberiusbrown/Ardens, MIT) as a reference.
//
// Speed matters more than cycle exactness: timers are brought up to date
// only when the program looks at them or one of their interrupts is due, and
// the chip skips straight to the next interrupt while it sleeps (Arduboy2
// sleeps between frames). Even so, an emulated instruction costs about 55
// ESP32-S3 cycles, so a game runs at full speed only while it sleeps more
// than about 70% of each frame; busier games run slower.
#if defined(BOARD_LILYGO_T5S3_PRO) || defined(BOARD_SEEED_STICKY) || defined(BOARD_METALIO_EINK4_PLUS)
#include "AvrCore.h"
#include <stdlib.h>
#include <string.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_random.h>  // esp_random(): no longer via esp_system.h in ESP-IDF 6

// ---- data space ------------------------------------------------------------
#define DATA_END 0x0B00  // 32 registers, 224 I/O, 2.5 KB SRAM
#define RAMEND 0x0AFF
#define PINB 0x23
#define DDRB 0x24
#define PORTB 0x25
#define PINC 0x26
#define DDRC 0x27
#define PORTC 0x28
#define PIND 0x29
#define DDRD 0x2A
#define PORTD 0x2B
#define PINE 0x2C
#define DDRE 0x2D
#define PORTE 0x2E
#define PINF 0x2F
#define DDRF 0x30
#define PORTF 0x31
#define TIFR0 0x35
#define TIFR1 0x36
#define TIFR3 0x38
#define TIFR4 0x39
#define PCIFR 0x3B
#define EIFR 0x3C
#define EECR 0x3F
#define EEDR 0x40
#define EEARL 0x41
#define EEARH 0x42
#define TCCR0A 0x44
#define TCCR0B 0x45
#define TCNT0 0x46
#define OCR0A 0x47
#define OCR0B 0x48
#define PLLCSR 0x49
#define SPCR 0x4C
#define SPSR 0x4D
#define SPDR 0x4E
#define SMCR 0x53
#define SPL 0x5D
#define SPH 0x5E
#define SREG 0x5F
#define TIMSK0 0x6E
#define TIMSK1 0x6F
#define TIMSK3 0x71
#define TIMSK4 0x72
#define ADCL 0x78
#define ADCH 0x79
#define ADCSRA 0x7A
#define T1BASE 0x80  // TCCR1A; timer 3 is the same at 0x90
#define T3BASE 0x90
#define TCNT4 0xBE
#define TC4H 0xBF
#define TCCR4A 0xC0
#define TCCR4B 0xC1
#define TCCR4E 0xC4
#define OCR4A 0xCF
#define OCR4D 0xD2
#define UDCON 0xE0
#define USBCON 0xD8

#define FC 0x01
#define FZ 0x02
#define FN 0x04
#define FV 0x08
#define FS 0x10
#define FH 0x20
#define FT 0x40
#define FI 0x80

// ---- timers ----------------------------------------------------------------
// A timer's place in its counting period is `pos`: the count itself when it
// counts up and wraps, and 0..2*TOP-1 (up, then down) in phase-correct modes.
// Each event (overflow, compare match) is a position that sets a flag.
enum { TIMER0, TIMER1, TIMER3, TIMER4, TIMERS };
typedef struct {
    uint32_t last;    // cycle `pos` and `rem` are current at
    uint32_t rem;     // cycles since the last tick
    uint32_t pos, period;  // period 0: stopped
    uint32_t next;    // cycle of the next event an enabled interrupt waits for
    uint16_t top;
    uint8_t shift;    // prescaler 1 << shift
    uint8_t updown;
    uint8_t tifr, timsk, nev;
    struct { uint32_t pos; uint8_t flag; } ev[6];
} Timer;

typedef struct {
    uint8_t ram[1024];  // page * 128 + column
    uint8_t col, page, colStart, colEnd, pageStart, pageEnd, mode;
    uint8_t remap, comFlip, invert, on, allOn, startLine, offset;
    uint8_t cmd, args[8], argCount, argsLeft;
    uint8_t sinceFrame;  // runs since the game last finished a whole screen
} Oled;

#define FLASH_BYTES 32768
#define SENTINEL 0x0001  // a reserved opcode avr-gcc never emits
// The chip's state and program go in internal RAM when they fit, else PSRAM
// (measured no slower). Only the bytes the program uses are kept; past them,
// the chip reads erased flash.
typedef struct {
    uint16_t* flash;
    uint32_t flashBytes, flashWords;
    uint8_t data[DATA_END];
    uint8_t eeprom[1024];
    uint8_t shown[1024];  // the last whole screen
    Oled oled;
    Timer timer[TIMERS];
    uint16_t ocr4[4];     // timer 4's 10-bit compare registers A, B, C, D
    uint8_t temp[2];      // 16-bit register latch, timers 1 and 3
    uint32_t cyc, stop, nextCheck;
    uint16_t pc;
    uint8_t sleeping, inhibit, buttons;
    // SPI
    uint32_t spiDone;
    uint8_t spiBusy, spif;
    // Speaker: port writes that flip PC6/PC7
    uint32_t edgeFirst, edgeLast, edges;
    unsigned toneHz;
    uint32_t awake;
    unsigned busy;
    uint32_t noise;
    uint32_t runs;  // since the game started
    void* code;     // the translated program (Ins[flashWords + 2])
    uint8_t translated;
} Avr;

static Avr* A;

static inline uint32_t tcount(const Timer* t) {
    return t->updown && t->pos > t->top ? t->period - t->pos : t->pos;
}

// Ticks from the timer's position until it next arrives at `pos` (1..period).
static inline uint32_t tdist(const Timer* t, uint32_t pos) {
    return pos > t->pos ? pos - t->pos : pos + t->period - t->pos;
}

static void tsync(Avr* a, Timer* t) {
    const uint32_t now = a->cyc;
    if (!t->period) { t->last = now; t->rem = 0; return; }
    const uint32_t el = now - t->last + t->rem;
    const uint32_t ticks = el >> t->shift;
    t->rem = el & ((1U << t->shift) - 1);
    t->last = now;
    if (!ticks) return;
    for (unsigned i = 0; i < t->nev; ++i)
        if (ticks >= tdist(t, t->ev[i].pos)) a->data[t->tifr] |= t->ev[i].flag;
    t->pos += ticks;
    if (t->pos >= t->period) t->pos = ticks < t->period ? t->pos - t->period : t->pos % t->period;
}

// The next cycle an enabled interrupt of this timer comes due. It stays
// right until that event or a change to the timer, so it is worked out only
// then (bringing the count up to date does not move it).
static void tnext(Avr* a, Timer* t) {
    t->next = a->cyc + 0x40000000U;
    if (!t->period) return;
    const uint8_t enabled = a->data[t->timsk];
    uint32_t best = 0xFFFFFFFFU;
    for (unsigned i = 0; i < t->nev; ++i) {
        if (!(enabled & t->ev[i].flag)) continue;
        const uint32_t dist = tdist(t, t->ev[i].pos);
        if (dist < best) best = dist;
    }
    if (best != 0xFFFFFFFFU) t->next = a->cyc + (best << t->shift) - t->rem;
}

static void addEvent(Timer* t, uint32_t pos, uint8_t flag) {
    if (t->nev < 6) { t->ev[t->nev].pos = pos; t->ev[t->nev].flag = flag; ++t->nev; }
}
// A compare match at count `v`: once going up, once coming down.
static void addCompare(Timer* t, uint16_t v, uint8_t flag) {
    if (v > t->top) return;
    addEvent(t, v, flag);
    if (t->updown && v && v < t->top) addEvent(t, t->period - v, flag);
}

static uint16_t reg16(const Avr* a, uint8_t addr) { return a->data[addr] | a->data[addr + 1] << 8; }

// Re-reads a timer's control registers. Call tsync() first; keeps the count.
static void tconf(Avr* a, int i) {
    Timer* t = &a->timer[i];
    const uint8_t* d = a->data;
    const uint32_t count = t->period ? tcount(t) : t->pos;
    static const uint8_t SHIFT8[8] = {0, 0, 3, 6, 8, 10, 0, 0};
    unsigned cs, wgm, tovAtTop = 1, topFlag = 0;
    t->nev = 0; t->updown = 0;
    if (i == TIMER0) {
        cs = d[TCCR0B] & 7;
        wgm = (d[TCCR0A] & 3) | (d[TCCR0B] >> 1 & 4);
        t->shift = SHIFT8[cs];
        switch (wgm) {
            case 1: t->top = 0xFF; t->updown = 1; break;
            case 2: t->top = d[OCR0A]; tovAtTop = t->top == 0xFF; break;
            case 5: t->top = d[OCR0A]; t->updown = 1; break;
            case 7: t->top = d[OCR0A]; break;
            default: t->top = 0xFF; break;
        }
        addCompare(t, d[OCR0A], 0x02);
        addCompare(t, d[OCR0B], 0x04);
    } else if (i == TIMER4) {
        cs = d[TCCR4B] & 15;
        t->shift = cs ? cs - 1 : 0;
        t->top = a->ocr4[2] & 0x3FF;
        addCompare(t, a->ocr4[0] & 0x3FF, 0x40);
        addCompare(t, a->ocr4[1] & 0x3FF, 0x20);
        addCompare(t, a->ocr4[3] & 0x3FF, 0x80);
    } else {
        const uint8_t b = i == TIMER1 ? T1BASE : T3BASE;
        cs = d[b + 1] & 7;
        wgm = (d[b] & 3) | (d[b + 1] >> 1 & 0x0C);
        t->shift = SHIFT8[cs];
        const uint16_t icr = reg16(a, b + 6), ocra = reg16(a, b + 8);
        switch (wgm) {
            case 1: t->top = 0xFF; t->updown = 1; break;
            case 2: t->top = 0x1FF; t->updown = 1; break;
            case 3: t->top = 0x3FF; t->updown = 1; break;
            case 4: t->top = ocra; tovAtTop = ocra == 0xFFFF; break;
            case 5: t->top = 0xFF; break;
            case 6: t->top = 0x1FF; break;
            case 7: t->top = 0x3FF; break;
            case 8: case 10: t->top = icr; t->updown = 1; topFlag = 0x20; break;
            case 9: case 11: t->top = ocra; t->updown = 1; break;
            case 12: t->top = icr; tovAtTop = icr == 0xFFFF; topFlag = 0x20; break;
            case 14: t->top = icr; topFlag = 0x20; break;
            case 15: t->top = ocra; break;
            default: t->top = 0xFFFF; break;
        }
        addCompare(t, ocra, 0x02);
        addCompare(t, reg16(a, b + 10), 0x04);
        addCompare(t, reg16(a, b + 12), 0x08);
        if (topFlag) addEvent(t, t->top, topFlag);
    }
    const bool running = i == TIMER4 ? cs != 0 : (cs >= 1 && cs <= 5);
    if (!running) { t->period = 0; t->pos = count; return; }
    // Overflow: as the count wraps from TOP to 0, or at BOTTOM in phase correct
    // (CTC only overflows at MAX). Either way, arriving at position 0.
    const uint8_t tov = i == TIMER4 ? 0x04 : 0x01;
    t->period = t->updown ? 2U * (t->top ? t->top : 1) : t->top + 1U;
    if (t->updown || tovAtTop) addEvent(t, 0, tov);
    t->pos = count % t->period;
}

// ---- screen (SSD1306 over SPI) ---------------------------------------------
static void oledFrameDone(Avr* a) {
    memcpy(a->shown, a->oled.ram, sizeof(a->shown));
    a->oled.sinceFrame = 0;
}

static void oledByte(Avr* a, uint8_t v, bool isData) {
    Oled* o = &a->oled;
    if (isData) {
        o->ram[(o->page & 7) * 128 + (o->col & 127)] = v;
        if (o->mode == 0) {
            if (++o->col > o->colEnd || o->col > 127) {
                o->col = o->colStart;
                if (++o->page > o->pageEnd || o->page > 7) { o->page = o->pageStart; oledFrameDone(a); }
            }
        } else if (o->mode == 1) {
            if (++o->page > o->pageEnd || o->page > 7) {
                o->page = o->pageStart;
                if (++o->col > o->colEnd || o->col > 127) { o->col = o->colStart; oledFrameDone(a); }
            }
        } else o->col = (o->col + 1) & 127;
        return;
    }
    if (o->argsLeft) {
        if (o->argCount < sizeof(o->args)) o->args[o->argCount++] = v;
        if (--o->argsLeft) return;
        switch (o->cmd) {
            case 0x20: o->mode = (o->args[0] & 3) == 3 ? 2 : o->args[0] & 3; break;
            case 0x21: o->colStart = o->args[0] & 127; o->colEnd = o->args[1] & 127; o->col = o->colStart; break;
            case 0x22: o->pageStart = o->args[0] & 7; o->pageEnd = o->args[1] & 7; o->page = o->pageStart; break;
            case 0xD3: o->offset = o->args[0] & 63; break;
        }
        return;
    }
    o->cmd = v; o->argCount = 0;
    switch (v) {
        case 0x20: case 0x81: case 0x8D: case 0xA8: case 0xD3: case 0xD5: case 0xD6:
        case 0xD9: case 0xDA: case 0xDB: o->argsLeft = 1; return;
        case 0x21: case 0x22: case 0xA3: o->argsLeft = 2; return;
        case 0x26: case 0x27: o->argsLeft = 6; return;
        case 0x29: case 0x2A: o->argsLeft = 5; return;
        case 0xA0: o->remap = 0; return;
        case 0xA1: o->remap = 1; return;
        case 0xA4: o->allOn = 0; return;
        case 0xA5: o->allOn = 1; return;
        case 0xA6: o->invert = 0; return;
        case 0xA7: o->invert = 1; return;
        case 0xAE: o->on = 0; return;
        case 0xAF: o->on = 1; return;
    }
    if (v < 0x10) o->col = (o->col & 0x70) | (v & 15);
    else if (v < 0x20) o->col = (o->col & 0x0F) | (v & 7) << 4;
    else if (v >= 0x40 && v < 0x80) o->startLine = v & 63;
    else if (v >= 0xB0 && v < 0xB8) o->page = v & 7;
    else if (v >= 0xC0 && v < 0xD0) o->comFlip = v >= 0xC8;
}

// ---- I/O registers -----------------------------------------------------------
static void spiUpdate(Avr* a) {
    if (a->spiBusy && (int32_t)(a->cyc - a->spiDone) >= 0) { a->spiBusy = 0; a->spif = 1; }
}

static uint8_t pins(const Avr* a, uint8_t port, uint8_t outside) {
    const uint8_t ddr = a->data[port - 1];
    return (a->data[port] & ddr) | (outside & ~ddr);
}

static int timerOf(uint8_t addr) {
    if (addr == TIFR0 || addr == TIMSK0 || (addr >= TCCR0A && addr <= OCR0B)) return TIMER0;
    if (addr == TIFR1 || addr == TIMSK1 || (addr >= T1BASE && addr <= T1BASE + 13)) return TIMER1;
    if (addr == TIFR3 || addr == TIMSK3 || (addr >= T3BASE && addr <= T3BASE + 13)) return TIMER3;
    if (addr == TIFR4 || addr == TIMSK4 || (addr >= TCNT4 && addr <= TCCR4E) || (addr >= OCR4A && addr <= OCR4D)) return TIMER4;
    return -1;
}

static uint8_t ioRead(Avr* a, uint16_t addr) {
    uint8_t* d = a->data;
    const uint8_t b = a->buttons;
    switch (addr) {
        // Buttons pull their pins low: Up PF7, Right PF6, Left PF5, Down PF4, A PE6, B PB4.
        case PINB: return pins(a, PORTB, b & 0x04 ? 0xEF : 0xFF);
        case PINC: return pins(a, PORTC, 0xFF);
        case PIND: return pins(a, PORTD, 0xFF);
        case PINE: return pins(a, PORTE, b & 0x08 ? 0xBF : 0xFF);
        case PINF: return pins(a, PORTF, (uint8_t)~(b & 0xF0));
        case SPSR: spiUpdate(a); return (a->spif ? 0x80 : 0) | (d[SPSR] & 0x01);
        case SPDR: spiUpdate(a); a->spif = 0; return 0;
        case PLLCSR: return d[PLLCSR] | (d[PLLCSR] & 0x02 ? 0x01 : 0);
        case TCNT0: tsync(a, &a->timer[TIMER0]); return (uint8_t)tcount(&a->timer[TIMER0]);
        case TIFR0: tsync(a, &a->timer[TIMER0]); return d[addr];
        case TIFR1: tsync(a, &a->timer[TIMER1]); return d[addr];
        case TIFR3: tsync(a, &a->timer[TIMER3]); return d[addr];
        case TIFR4: tsync(a, &a->timer[TIMER4]); return d[addr];
        case TCNT4: {
            Timer* t = &a->timer[TIMER4]; tsync(a, t);
            const uint32_t c = tcount(t); d[TC4H] = c >> 8 & 3; return (uint8_t)c;
        }
        case OCR4A: case OCR4A + 1: case OCR4A + 2: case OCR4D:
            d[TC4H] = a->ocr4[addr - OCR4A] >> 8 & 3; return (uint8_t)a->ocr4[addr - OCR4A];
    }
    // Timers 1 and 3: 16-bit registers read low byte first through a latch.
    if ((addr >= T1BASE + 4 && addr <= T1BASE + 13) || (addr >= T3BASE + 4 && addr <= T3BASE + 13)) {
        const int i = addr < T3BASE ? 0 : 1;
        const uint8_t b = i ? T3BASE : T1BASE;
        if ((addr - b) & 1) return a->temp[i];
        if (addr == b + 4) {
            Timer* t = &a->timer[i ? TIMER3 : TIMER1]; tsync(a, t);
            const uint32_t c = tcount(t); a->temp[i] = c >> 8; return (uint8_t)c;
        }
        a->temp[i] = d[addr + 1]; return d[addr];
    }
    return d[addr];
}

static void speakerEdge(Avr* a, uint8_t before, uint8_t after) {
    if (!((before ^ after) & 0xC0)) return;
    if (!a->edges) a->edgeFirst = a->cyc;
    a->edgeLast = a->cyc;
    ++a->edges;
}

static void eepromControl(Avr* a, uint8_t v) {
    uint8_t* d = a->data;
    const unsigned at = (d[EEARL] | d[EEARH] << 8) & 0x3FF;
    if (v & 0x01) d[EEDR] = a->eeprom[at];  // EERE: read
    if ((v & 0x02) && (d[EECR] & 0x04)) {   // EEPE after EEMPE: write (instantly)
        switch (v >> 4 & 3) {
            case 0: a->eeprom[at] = d[EEDR]; break;   // erase and write
            case 1: a->eeprom[at] = 0xFF; break;      // erase only
            case 2: a->eeprom[at] &= d[EEDR]; break;  // write only
        }
        v &= ~0x04;
    }
    d[EECR] = v & ~0x03;
}

static void ioWrite(Avr* a, uint16_t addr, uint8_t v) {
    uint8_t* d = a->data;
    switch (addr) {
        case PINB: case PIND: case PINE: case PINF: d[addr + 2] ^= v; return;  // writing 1 toggles
        case PINC: { const uint8_t before = d[PORTC]; d[PORTC] ^= v; speakerEdge(a, before, d[PORTC]); return; }
        case PORTC: speakerEdge(a, d[PORTC], v); d[PORTC] = v; return;
        case SPDR: {
            spiUpdate(a);
            a->spif = 0;
            // Clock: fosc / {4, 16, 64, 128}, doubled by SPI2X. Eight clocks a byte.
            static const uint16_t DIV[4] = {4, 16, 64, 128};
            const uint32_t div = DIV[d[SPCR] & 3] >> (d[SPSR] & 1);
            if (d[SPCR] & 0x80) {  // SPIE: an interrupt when the byte is out
                a->spiBusy = 1; a->spiDone = a->cyc + 8 * div;
                a->nextCheck = a->cyc;
            } else {
                // Otherwise the byte is out at once: games poll SPIF after each of
                // the 1024 bytes of a screen, and nothing gains from the wait.
                a->spiBusy = 0; a->spif = 1;
            }
            // Arduboy screen: chip select PD6 low, PD4 high for data.
            if (!(d[PORTD] & 0x40)) oledByte(a, v, d[PORTD] & 0x10);
            return;
        }
        case SPSR: d[SPSR] = (d[SPSR] & ~1) | (v & 1); return;
        case EECR: eepromControl(a, v); return;
        case ADCSRA: {
            uint8_t next = (v & ~0x50) | (d[ADCSRA] & 0x10 & ~(v & 0x10));  // writing ADIF clears it
            if ((v & 0xC0) == 0xC0) {  // ADEN + ADSC: a reading of noise, finished at once
                a->noise = a->noise * 1103515245U + 12345U + a->cyc;
                const uint16_t r = (a->noise >> 16) & 0x3FF;
                d[ADCL] = r; d[ADCH] = r >> 8;
                next |= 0x10;
            }
            d[ADCSRA] = next;
            a->nextCheck = a->cyc;
            return;
        }
    }
    const int ti = timerOf(addr);
    if (ti < 0) { d[addr] = v; return; }
    Timer* t = &a->timer[ti];
    tsync(a, t);
    if (addr == TIFR0 || addr == TIFR1 || addr == TIFR3 || addr == TIFR4) d[addr] &= ~v;  // writing 1 clears
    else if (addr == TIMSK0 || addr == TIMSK1 || addr == TIMSK3 || addr == TIMSK4) d[addr] = v;
    else if (addr == TCNT0) { d[addr] = v; t->pos = v; tconf(a, ti); }
    else if (ti == TIMER4) {
        if (addr == TCNT4) { t->pos = (d[TC4H] & 3) << 8 | v; tconf(a, ti); }
        else if (addr == TC4H) d[addr] = v & 7;
        else if (addr >= OCR4A && addr <= OCR4D) { a->ocr4[addr - OCR4A] = (d[TC4H] & 3) << 8 | v; d[addr] = v; tconf(a, ti); }
        else { d[addr] = v; tconf(a, ti); }
    } else if (ti == TIMER1 || ti == TIMER3) {
        const uint8_t b = ti == TIMER1 ? T1BASE : T3BASE;
        const int k = ti == TIMER1 ? 0 : 1;
        if (addr >= b + 4) {
            if ((addr - b) & 1) { a->temp[k] = v; return; }  // high byte waits for the low
            if (addr == b + 4) t->pos = (uint32_t)(a->temp[k] << 8 | v);
            d[addr] = v; d[addr + 1] = a->temp[k];
        } else d[addr] = v;
        tconf(a, ti);
    } else { d[addr] = v; tconf(a, ti); }
    tnext(a, t);
    a->nextCheck = a->cyc;
}

// SBI / CBI: one bit, which on flag and PIN registers is a single write.
static void ioBit(Avr* a, uint16_t addr, uint8_t bit, bool set) {
    const uint8_t mask = 1 << bit;
    switch (addr) {
        case PINB: case PINC: case PIND: case PINE: case PINF:
        case TIFR0: case TIFR1: case TIFR3: case TIFR4: case PCIFR: case EIFR:
            if (set) ioWrite(a, addr, mask);
            return;
    }
    const uint8_t v = a->data[addr];
    ioWrite(a, addr, set ? v | mask : v & ~mask);
}

// ---- interrupts --------------------------------------------------------------
// The highest-priority interrupt waiting, its flag cleared; -1 when none.
// Whether an enabled interrupt is already waiting. When interrupts are turned
// back on (function prologues do it constantly) and none is, the next one
// comes at its scheduled time: no need to stop and look.
static inline bool interruptWaiting(const Avr* a) {
    const uint8_t* d = a->data;
    return (d[TIFR0] & d[TIMSK0] & 0x07) || (d[TIFR1] & d[TIMSK1] & 0x2F) || (d[TIFR3] & d[TIMSK3] & 0x2F) ||
           (d[TIFR4] & d[TIMSK4] & 0xE4) || (d[ADCSRA] & 0x18) == 0x18 || ((d[SPCR] & 0x80) && (a->spif || a->spiBusy));
}

static int takeInterrupt(Avr* a) {
    uint8_t* d = a->data;
    uint8_t f;
    if ((f = d[TIFR1] & d[TIMSK1] & 0x2F)) {
        const int v = f & 0x20 ? 16 : f & 0x02 ? 17 : f & 0x04 ? 18 : f & 0x08 ? 19 : 20;
        static const uint8_t BIT[5] = {0x20, 0x02, 0x04, 0x08, 0x01};
        d[TIFR1] &= ~BIT[v - 16]; return v;
    }
    if ((f = d[TIFR0] & d[TIMSK0] & 0x07)) {
        if (f & 0x02) { d[TIFR0] &= ~0x02; return 21; }
        if (f & 0x04) { d[TIFR0] &= ~0x04; return 22; }
        d[TIFR0] &= ~0x01; return 23;
    }
    if (d[SPCR] & 0x80) { spiUpdate(a); if (a->spif) { a->spif = 0; return 24; } }
    if ((d[ADCSRA] & 0x18) == 0x18) { d[ADCSRA] &= ~0x10; return 29; }
    if ((f = d[TIFR3] & d[TIMSK3] & 0x2F)) {
        const int v = f & 0x20 ? 31 : f & 0x02 ? 32 : f & 0x04 ? 33 : f & 0x08 ? 34 : 35;
        static const uint8_t BIT[5] = {0x20, 0x02, 0x04, 0x08, 0x01};
        d[TIFR3] &= ~BIT[v - 31]; return v;
    }
    if ((f = d[TIFR4] & d[TIMSK4] & 0xE4)) {
        if (f & 0x40) { d[TIFR4] &= ~0x40; return 38; }
        if (f & 0x20) { d[TIFR4] &= ~0x20; return 39; }
        if (f & 0x80) { d[TIFR4] &= ~0x80; return 40; }
        d[TIFR4] &= ~0x04; return 41;
    }
    return -1;
}

static inline uint16_t getSp(const uint8_t* d) { return d[SPL] | d[SPH] << 8; }
static inline void setSp(uint8_t* d, uint16_t sp) { d[SPL] = sp; d[SPH] = sp >> 8; }
static inline void storeByte(Avr* a, uint16_t at, uint8_t v) {
    if (at < DATA_END) a->data[at] = v;
}
// Return addresses go on the stack low byte first, so they read big-endian.
static inline void pushPc(Avr* a, uint16_t pc) {
    uint8_t* d = a->data;
    uint16_t sp = getSp(d);
    storeByte(a, sp, (uint8_t)pc); --sp;
    storeByte(a, sp, pc >> 8); --sp;
    setSp(d, sp);
}
static inline uint16_t popPc(uint8_t* d) {
    uint16_t sp = getSp(d);
    ++sp; const uint8_t hi = sp < DATA_END ? d[sp] : 0;
    ++sp; const uint8_t lo = sp < DATA_END ? d[sp] : 0;
    setSp(d, sp);
    return (hi << 8 | lo) & 0x3FFF;
}

// Brings timers up to date, takes a due interrupt, and sets when to look
// again. Asleep, it skips ahead to the next event.
static void service(Avr* a) {
    uint8_t* d = a->data;
    for (;;) {
        // Only a timer whose event is due needs bringing up to date here.
        uint32_t next = a->stop;
        for (int i = 0; i < TIMERS; ++i) {
            Timer* t = &a->timer[i];
            if ((int32_t)(a->cyc - t->next) >= 0) { tsync(a, t); tnext(a, t); }
            if ((int32_t)(t->next - next) < 0) next = t->next;
        }
        if (a->inhibit) {  // one instruction runs after SEI / RETI first
            a->inhibit = 0;
            a->nextCheck = a->cyc + 1;
            return;
        }
        if (d[SREG] & FI) {
            const int v = takeInterrupt(a);
            if (v >= 0) {
                if (a->sleeping) { a->sleeping = 0; a->cyc += 4; }
                pushPc(a, a->pc);
                d[SREG] &= ~FI;
                a->pc = (uint16_t)(v * 2);
                a->cyc += 5;
            }
        }
        if (a->spiBusy && (d[SPCR] & 0x80) && (int32_t)(a->spiDone - a->cyc) > 0 &&
            (int32_t)(a->spiDone - next) < 0) next = a->spiDone;
        if ((int32_t)(next - a->cyc) < 0) next = a->cyc;
        a->nextCheck = next;
        if (!a->sleeping || (int32_t)(a->cyc - a->stop) >= 0) return;
        a->cyc = next == a->cyc ? a->cyc + 1 : next;  // asleep until then
        if ((int32_t)(a->cyc - a->stop) >= 0) { a->cyc = a->stop; return; }
    }
}

// ---- flags --------------------------------------------------------------------
// Flags without branches. For x + y (+c) = r, x ^ y ^ r has the carry into
// each bit: bit 8 is C and bit 4 is H. The same holds for the borrows of x - y.
static inline uint32_t flagsAdd(uint32_t s, uint32_t x, uint32_t y, uint32_t r16) {
    const uint32_t r = r16 & 0xFF, cv = x ^ y ^ r16;
    const uint32_t v = ((x ^ r) & (y ^ r)) >> 7, n = r >> 7;
    return (s & (FI | FT)) | (r16 >> 8 & 1) | (cv << 1 & FH) | v << 3 | n << 2 | (n ^ v) << 4 | (r == 0) << 1;
}
static inline uint32_t flagsSub(uint32_t s, uint32_t x, uint32_t y, uint32_t r16, bool keepZ) {
    const uint32_t r = r16 & 0xFF, cv = x ^ y ^ r16;
    const uint32_t v = ((x ^ y) & (x ^ r)) >> 7, n = r >> 7;
    const uint32_t z = keepZ ? (r == 0) & (s >> 1) : (r == 0);
    return (s & (FI | FT)) | (r16 >> 8 & 1) | (cv << 1 & FH) | v << 3 | n << 2 | (n ^ v) << 4 | z << 1;
}
static inline uint32_t flagsLogic(uint32_t s, uint32_t r) {
    const uint32_t n = r >> 7;
    return (s & (FI | FT | FH | FC)) | n << 2 | n << 4 | (r == 0) << 1;
}
// Shifts right: C is the bit shifted out, V = N ^ C.
static inline uint32_t flagsShift(uint32_t s, uint32_t x, uint32_t r) {
    const uint32_t c = x & 1, n = r >> 7, v = n ^ c;
    return (s & (FI | FT | FH)) | c | n << 2 | v << 3 | (n ^ v) << 4 | (r == 0) << 1;
}

#define TWO_WORDS(op) (((op) & 0xFC0F) == 0x9000 || ((op) & 0xFE0C) == 0x940C)

// ---- the translated program ---------------------------------------------------------
// Each program word is decoded once, when the game loads, into its handler
// and operands, so running an instruction is a load and a jump with nothing
// left to decode. Pairs avr-gcc emits for 16-bit arithmetic (add + adc,
// subi + sbci, cp + cpc...) and runs of push / pop become one step; the
// second word of a pair keeps its own entry, for jumps into the middle.
typedef struct {
    void* h;      // handler: an H_ number until the first run, then its address
    uint8_t a, b;
    uint16_t k;
} Ins;

enum {
    H_NOP, H_WRAP, H_MOVW, H_MULS, H_MULX, H_MUL, H_CPC, H_SBC, H_ADD, H_CPSE, H_CP, H_SUB, H_ADC,
    H_AND, H_EOR, H_OR, H_MOV, H_CPI, H_SBCI, H_SUBI, H_ORI, H_ANDI, H_LDI, H_ADIW, H_SBIW, H_LDD, H_STD,
    H_LDS, H_LDS_RAM, H_LD_ZP, H_LD_MZ, H_LD_YP, H_LD_MY, H_LD_X, H_LD_XP, H_LD_MX, H_LPM, H_LPMP, H_LPM0, H_POP,
    H_STS, H_STS_RAM, H_ST_ZP, H_ST_MZ, H_ST_YP, H_ST_MY, H_ST_X, H_ST_XP, H_ST_MX, H_PUSH,
    H_COM, H_NEG, H_SWAP, H_INC, H_DEC, H_ASR, H_LSR, H_ROR, H_BSET, H_BCLR, H_SEI, H_RET, H_RETI, H_SLEEP,
    H_IJMP, H_ICALL, H_JMP, H_CALL, H_CBI, H_SBI, H_SBIC, H_SBIS,
    H_IN, H_IN_PLAIN, H_IN_SREG, H_OUT, H_OUT_PLAIN, H_OUT_SREG,
    H_BLD, H_BST, H_SBRC, H_SBRS, H_RJMP, H_RCALL, H_BRBS, H_BRBC,
    H_ADD16, H_ADC16, H_SUB16, H_SBC16, H_SUBI16, H_SBCI16, H_CP16, H_CPC16, H_CPI16, H_PUSHN, H_POPN,
    H_DIV16, H_DIV32, H_DIV64,
    H_COUNT
};

// I/O registers (0x20..0x5F) whose value ioRead() works out; the rest read as stored.
static bool plainRead(unsigned addr) {
    switch (addr) {
        case PINB: case PINC: case PIND: case PINE: case PINF: case TIFR0: case TIFR1: case TIFR3: case TIFR4:
        case TCNT0: case PLLCSR: case SPSR: case SPDR: case SREG: return false;
    }
    return true;
}

static void decodeOne(Ins* in, unsigned w, unsigned nx, unsigned i, unsigned words) {
#define TARGET(t) ((((t) & 0x3FFF) > words) ? words : ((t) & 0x3FFF))
    const unsigned h = w >> 8, rd = w >> 4 & 31, rr = (w & 15) | (w >> 5 & 16), lo = w & 15;
    const unsigned skip = TWO_WORDS(nx) ? 2 : 1;
    unsigned id = H_NOP, x = 0, y = 0, k = 0;
    if (h == 0x01) { id = H_MOVW; x = (w >> 4 & 15) * 2; y = (w & 15) * 2; }
    else if (h == 0x02) { id = H_MULS; x = 16 + (w >> 4 & 15); y = 16 + (w & 15); }
    else if (h == 0x03) { id = H_MULX; x = 16 + (w >> 4 & 7); y = 16 + (w & 7); k = w & 0x88; }
    else if (h >= 0x04 && h < 0x30) {
        static const uint8_t TWO[11] = {H_CPC, H_SBC, H_ADD, H_CPSE, H_CP, H_SUB, H_ADC, H_AND, H_EOR, H_OR, H_MOV};
        id = TWO[(h >> 2) - 1]; x = rd; y = rr;
        if (id == H_CPSE) k = skip;
    } else if ((h >= 0x30 && h < 0x80) || (h >= 0xE0 && h < 0xF0)) {
        static const uint8_t IMM[5] = {H_CPI, H_SBCI, H_SUBI, H_ORI, H_ANDI};
        id = h >= 0xE0 ? H_LDI : IMM[(h >> 4) - 3];
        x = 16 + (w >> 4 & 15); y = (w & 15) | (w >> 4 & 0xF0);
    } else if ((w & 0xD000) == 0x8000) {
        id = w & 0x0200 ? H_STD : H_LDD; x = rd; y = (w & 7) | (w >> 7 & 0x18) | (w >> 8 & 0x20); k = w & 8 ? 28 : 30;
    } else if (h == 0x90 || h == 0x91) {
        static const uint8_t LOAD[16] = {H_LDS, H_LD_ZP, H_LD_MZ, H_NOP, H_LPM, H_LPMP, H_LPM, H_LPMP,
                                         H_NOP, H_LD_YP, H_LD_MY, H_NOP, H_LD_X, H_LD_XP, H_LD_MX, H_POP};
        id = LOAD[lo]; x = rd;
        if (id == H_LDS) { k = nx; if (nx >= 0x100 && nx < DATA_END) id = H_LDS_RAM; }
    } else if (h == 0x92 || h == 0x93) {
        static const uint8_t STORE[16] = {H_STS, H_ST_ZP, H_ST_MZ, H_NOP, H_NOP, H_NOP, H_NOP, H_NOP,
                                          H_NOP, H_ST_YP, H_ST_MY, H_NOP, H_ST_X, H_ST_XP, H_ST_MX, H_PUSH};
        id = STORE[lo]; x = rd;
        if (id == H_STS) { k = nx; if (nx >= 0x100 && nx < DATA_END) id = H_STS_RAM; }
    } else if (h == 0x94 || h == 0x95) {
        static const uint8_t ONE[16] = {H_COM, H_NEG, H_SWAP, H_INC, H_NOP, H_ASR, H_LSR, H_ROR,
                                        H_NOP, H_NOP, H_DEC, H_NOP, H_JMP, H_JMP, H_CALL, H_CALL};
        id = ONE[lo]; x = rd;
        if (lo == 8) {
            if (!(w & 0x0100)) {
                x = 1U << (w >> 4 & 7);
                id = w & 0x80 ? H_BCLR : x == FI ? H_SEI : H_BSET;
            } else id = w == 0x9508 ? H_RET : w == 0x9518 ? H_RETI : w == 0x9588 ? H_SLEEP :
                        (w == 0x95C8 || w == 0x95D8) ? H_LPM0 : H_NOP;
        } else if (lo == 9) id = w & 0x0100 ? H_ICALL : H_IJMP;
        else if (lo >= 12) k = TARGET(nx);
    } else if (h == 0x96 || h == 0x97) {
        id = h == 0x96 ? H_ADIW : H_SBIW; x = 24 + (w >> 3 & 6); y = (w & 15) | (w >> 2 & 0x30);
    } else if (h >= 0x98 && h < 0x9C) {
        static const uint8_t BIT[4] = {H_CBI, H_SBIC, H_SBI, H_SBIS};
        id = BIT[h - 0x98]; x = 0x20 + (w >> 3 & 31); y = w & 7; k = skip;
    } else if (h >= 0x9C && h < 0xA0) { id = H_MUL; x = rd; y = rr; }
    else if (h >= 0xB0 && h < 0xC0) {
        x = rd; y = 0x20 + ((w & 15) | (w >> 5 & 0x30));
        if (h < 0xB8) id = y == SREG ? H_IN_SREG : plainRead(y) ? H_IN_PLAIN : H_IN;
        else id = y == SREG ? H_OUT_SREG : (y == SPL || y == SPH) ? H_OUT_PLAIN : H_OUT;
    } else if (h >= 0xC0 && h < 0xE0) {
        const int rel = (int16_t)(w << 4) >> 4;
        id = h < 0xD0 ? H_RJMP : H_RCALL; k = TARGET(i + 1 + rel);
    } else if (h >= 0xF0 && h < 0xF8) {
        const int rel = (int8_t)(w >> 2 & 0xFE) >> 1;
        id = h < 0xF4 ? H_BRBS : H_BRBC; x = 1U << (w & 7); k = TARGET(i + 1 + rel);
    } else if (h >= 0xF8) {
        static const uint8_t BITS[4] = {H_BLD, H_BST, H_SBRC, H_SBRS};
        id = BITS[(h - 0xF8) >> 1]; x = rd; y = w & 7;
        if (id >= H_SBRC) { y = 1U << (w & 7); k = skip; }
    }
    in->h = (void*)(uintptr_t)id; in->a = (uint8_t)x; in->b = (uint8_t)y; in->k = (uint16_t)k;
#undef TARGET
}

// avr-gcc's division routines (libgcc: __udivmodhi4, __udivmodsi4, __udivmod64),
// word for word. They are bit-by-bit loops of 200 to 2000 cycles that games
// lean on heavily; where a program has one, entering it runs the division
// natively instead (op_div16 / 32 / 64) and charges about the same time.
static const uint16_t UDIVMODHI4[20] = {
    0x1BAA, 0x1BBB, 0xE151, 0xC007, 0x1FAA, 0x1FBB, 0x17A6, 0x07B7, 0xF010, 0x1BA6, 0x0BB7, 0x1F88,
    0x1F99, 0x955A, 0xF7A9, 0x9580, 0x9590, 0x01BC, 0x01CD, 0x9508,
};
static const uint16_t UDIVMODSI4[34] = {
    0xE2A1, 0x2E1A, 0x1BAA, 0x1BBB, 0x01FD, 0xC00D, 0x1FAA, 0x1FBB, 0x1FEE, 0x1FFF, 0x17A2, 0x07B3,
    0x07E4, 0x07F5, 0xF020, 0x1BA2, 0x0BB3, 0x0BE4, 0x0BF5, 0x1F66, 0x1F77, 0x1F88, 0x1F99, 0x941A,
    0xF769, 0x9560, 0x9570, 0x9580, 0x9590, 0x019B, 0x01AC, 0x01BD, 0x01CF, 0x9508,
};
static const uint16_t UDIVMOD64[81] = {
    0x2488, 0x2499, 0x01F4, 0x01E4, 0xE4B0, 0x939F, 0x27AA, 0x159A, 0x048B, 0x049C, 0x05ED, 0x05FE,
    0x05CF, 0x07D0, 0x07A1, 0xF498, 0x2FAD, 0x2FDC, 0x2FCF, 0x2FFE, 0x2DE9, 0x2C98, 0x2E89, 0x2F98,
    0x2F87, 0x2F76, 0x2F65, 0x2F54, 0x2F43, 0x2F32, 0x2722, 0x50B8, 0xF731, 0x91BF, 0xC027, 0x2E1B,
    0x91BF, 0x27BB, 0x0F22, 0x1F33, 0x1F44, 0x1F55, 0x1F66, 0x1F77, 0x1F88, 0x1F99, 0x1C88, 0x1C99,
    0x1FEE, 0x1FFF, 0x1FCC, 0x1FDD, 0x1FAA, 0x1FBB, 0x148A, 0x049B, 0x05EC, 0x05FD, 0x05CE, 0x05DF,
    0x07A0, 0x07B1, 0xF048, 0x188A, 0x089B, 0x09EC, 0x09FD, 0x09CE, 0x09DF, 0x0BA0, 0x0BB1, 0x6021,
    0x941A, 0xF6E1, 0xF42E, 0x0194, 0x01AF, 0x01BE, 0x01CD, 0x0C00, 0x9508,
};

// Decodes the program into `code` (words + 2 entries; the last two send a
// program that runs off its end back to 0).
static void translate(Ins* code, const uint16_t* flash, unsigned words) {
    for (unsigned i = 0; i < words; ++i)
        decodeOne(&code[i], flash[i], i + 1 < words ? flash[i + 1] : 0xFFFF, i, words);
    for (unsigned i = words; i < words + 2; ++i) {
        code[i].h = (void*)(uintptr_t)H_WRAP; code[i].a = code[i].b = 0; code[i].k = 0;
    }
#define ID(i) ((unsigned)(uintptr_t)code[i].h)
    // Runs first (their entries are read as plain PUSH / POP by the handler).
    for (unsigned i = words; i-- > 0;) {
        const unsigned id = ID(i);
        if (id != H_PUSH && id != H_POP) continue;
        const unsigned run = id == H_PUSH ? H_PUSHN : H_POPN;
        const unsigned next = ID(i + 1);
        // The entry after this one is the same kind: still plain, or already a run.
        const unsigned rest = next == run ? code[i + 1].k : next == id ? 1 : 0;
        if (rest) { code[i].k = (uint16_t)(rest + 1); code[i].h = (void*)(uintptr_t)run; }
    }
    for (unsigned i = 0; i + 1 < words; ++i) {
        const unsigned id = ID(i), next = ID(i + 1);
        unsigned fused = 0;
        if (id == H_ADD && next == H_ADC) fused = H_ADD16;
        else if (id == H_ADC && next == H_ADC) fused = H_ADC16;
        else if (id == H_SUB && next == H_SBC) fused = H_SUB16;
        else if (id == H_SBC && next == H_SBC) fused = H_SBC16;
        else if (id == H_SUBI && next == H_SBCI) fused = H_SUBI16;
        else if (id == H_SBCI && next == H_SBCI) fused = H_SBCI16;
        else if (id == H_CP && next == H_CPC) fused = H_CP16;
        else if (id == H_CPC && next == H_CPC) fused = H_CPC16;
        else if (id == H_CPI && next == H_CPC) fused = H_CPI16;
        if (!fused) continue;
        code[i].h = (void*)(uintptr_t)fused;
        ++i;  // pairs do not overlap
    }
    static const struct { const uint16_t* words; uint16_t count, id; } NATIVE[3] = {
        {UDIVMODHI4, sizeof(UDIVMODHI4) / 2, H_DIV16}, {UDIVMODSI4, sizeof(UDIVMODSI4) / 2, H_DIV32},
        {UDIVMOD64, sizeof(UDIVMOD64) / 2, H_DIV64},
    };
    for (unsigned n = 0; n < 3; ++n)
        for (unsigned i = 0; i + NATIVE[n].count <= words; ++i)
            if (flash[i] == NATIVE[n].words[0] && !memcmp(&flash[i], NATIVE[n].words, NATIVE[n].count * 2))
                code[i].h = (void*)(uintptr_t)NATIVE[n].id;
#undef ID
}

// ---- the processor ----------------------------------------------------------------
// A threaded interpreter over the translated program (GCC's computed goto):
// each handler ends by loading the next entry and jumping to its handler.
void inkAvrRun(uint8_t buttons, uint32_t cycles) {
    Avr* const a = A;
    if (!a) return;
    Ins* const code = (Ins*)a->code;
    const uint32_t words = a->flashWords, flashBytes = a->flashBytes;
    if (!a->translated) {
        static const void* const LABELS[H_COUNT] = {
            [H_NOP] = &&op_nop, [H_WRAP] = &&op_wrap, [H_MOVW] = &&op_movw, [H_MULS] = &&op_muls, [H_MULX] = &&op_mulx,
            [H_MUL] = &&op_mul, [H_CPC] = &&op_cpc, [H_SBC] = &&op_sbc, [H_ADD] = &&op_add, [H_CPSE] = &&op_cpse,
            [H_CP] = &&op_cp, [H_SUB] = &&op_sub, [H_ADC] = &&op_adc, [H_AND] = &&op_and, [H_EOR] = &&op_eor,
            [H_OR] = &&op_or, [H_MOV] = &&op_mov, [H_CPI] = &&op_cpi, [H_SBCI] = &&op_sbci, [H_SUBI] = &&op_subi,
            [H_ORI] = &&op_ori, [H_ANDI] = &&op_andi, [H_LDI] = &&op_ldi, [H_ADIW] = &&op_adiw, [H_SBIW] = &&op_sbiw,
            [H_LDD] = &&op_ldd, [H_STD] = &&op_std, [H_LDS] = &&op_lds, [H_LDS_RAM] = &&op_lds_ram,
            [H_LD_ZP] = &&ld_zp, [H_LD_MZ] = &&ld_mz, [H_LD_YP] = &&ld_yp, [H_LD_MY] = &&ld_my, [H_LD_X] = &&ld_x,
            [H_LD_XP] = &&ld_xp, [H_LD_MX] = &&ld_mx, [H_LPM] = &&op_lpm, [H_LPMP] = &&op_lpmp, [H_LPM0] = &&op_lpm0,
            [H_POP] = &&op_pop, [H_STS] = &&op_sts, [H_STS_RAM] = &&op_sts_ram, [H_ST_ZP] = &&st_zp, [H_ST_MZ] = &&st_mz,
            [H_ST_YP] = &&st_yp, [H_ST_MY] = &&st_my, [H_ST_X] = &&st_x, [H_ST_XP] = &&st_xp, [H_ST_MX] = &&st_mx,
            [H_PUSH] = &&op_push, [H_COM] = &&op_com, [H_NEG] = &&op_neg, [H_SWAP] = &&op_swap, [H_INC] = &&op_inc,
            [H_DEC] = &&op_dec, [H_ASR] = &&op_asr, [H_LSR] = &&op_lsr, [H_ROR] = &&op_ror, [H_BSET] = &&op_bset,
            [H_BCLR] = &&op_bclr, [H_SEI] = &&op_sei, [H_RET] = &&op_ret, [H_RETI] = &&op_reti, [H_SLEEP] = &&op_sleep,
            [H_IJMP] = &&op_ijmp, [H_ICALL] = &&op_icall, [H_JMP] = &&op_jmp, [H_CALL] = &&op_call, [H_CBI] = &&op_cbi,
            [H_SBI] = &&op_sbi, [H_SBIC] = &&op_sbic, [H_SBIS] = &&op_sbis, [H_IN] = &&op_in, [H_IN_PLAIN] = &&op_in_plain,
            [H_IN_SREG] = &&op_in_sreg, [H_OUT] = &&op_out, [H_OUT_PLAIN] = &&op_out_plain, [H_OUT_SREG] = &&op_out_sreg,
            [H_BLD] = &&op_bld, [H_BST] = &&op_bst, [H_SBRC] = &&op_sbrc, [H_SBRS] = &&op_sbrs, [H_RJMP] = &&op_rjmp,
            [H_RCALL] = &&op_rcall, [H_BRBS] = &&op_brbs, [H_BRBC] = &&op_brbc, [H_ADD16] = &&op_add16,
            [H_ADC16] = &&op_adc16, [H_SUB16] = &&op_sub16, [H_SBC16] = &&op_sbc16, [H_SUBI16] = &&op_subi16,
            [H_SBCI16] = &&op_sbci16, [H_CP16] = &&op_cp16, [H_CPC16] = &&op_cpc16, [H_CPI16] = &&op_cpi16,
            [H_PUSHN] = &&op_pushn, [H_POPN] = &&op_popn,
            [H_DIV16] = &&op_div16, [H_DIV32] = &&op_div32, [H_DIV64] = &&op_div64,
        };
        for (uint32_t i = 0; i < words + 2; ++i) code[i].h = (void*)LABELS[(uintptr_t)code[i].h];
        a->translated = 1;
    }

    uint8_t* const d = a->data;
    const uint8_t* const fb = (const uint8_t*)a->flash;
    // Arduboy2 cuts its scrolling boot logo short while RIGHT is held: hold it
    // for the first two seconds. The logo waits in busy loops, which the
    // emulator runs far slower than sleeping game frames.
    if (a->runs < 120) { ++a->runs; buttons |= 0x40; }
    a->buttons = buttons;
    const uint32_t start = a->cyc;
    a->stop = start + cycles;
    a->edges = 0;
    a->awake = 0;
    uint32_t cyc = start;
    uint32_t s = d[SREG];
    uint32_t nc;
    const Ins* in;                                             // the instruction being run
    const Ins* ip = code + (a->pc > words ? words : a->pc);    // the one after it
    a->nextCheck = cyc;

#define PC ((uint32_t)(ip - code))
#define GOTO(t) do { uint32_t t_ = (uint32_t)(t) & 0x3FFF; if (t_ > words) t_ = words; ip = code + t_; } while (0)
#define PROGRAM_BYTE(z) ((uint32_t)((z) & 0x7FFF) < flashBytes ? fb[(z) & 0x7FFF] : 0xFF)
#define SYNC_OUT() do { d[SREG] = (uint8_t)s; a->cyc = cyc; a->pc = (uint16_t)PC; } while (0)
#define READ(addr, out) do { const uint32_t ad_ = (uint16_t)(addr); \
        if (ad_ >= 0x100) (out) = ad_ < DATA_END ? d[ad_] : 0; \
        else if (ad_ < 0x20) (out) = d[ad_]; \
        else if (ad_ == SREG) (out) = s; \
        else { a->cyc = cyc; (out) = ioRead(a, ad_); } } while (0)
#define WRITE(addr, val) do { const uint32_t ad_ = (uint16_t)(addr); const uint8_t v_ = (uint8_t)(val); \
        if (ad_ >= 0x100) { if (ad_ < DATA_END) d[ad_] = v_; } \
        else if (ad_ < 0x20) d[ad_] = v_; \
        else if (ad_ == SREG) { if ((v_ & ~s & FI) && interruptWaiting(a)) { a->inhibit = 1; a->nextCheck = nc = cyc; } s = v_; } \
        else { a->cyc = cyc; ioWrite(a, ad_, v_); if ((int32_t)(a->nextCheck - nc) < 0) nc = a->nextCheck; } } while (0)
// After control flow and I/O writes: stop when the next event is due. Straight
// runs of other instructions skip the check (every loop has a branch).
#define FAST() do { in = ip++; goto *in->h; } while (0)
#define NEXT() do { if ((int32_t)(cyc - nc) >= 0) goto check; FAST(); } while (0)
#define SKIP() do { ip += in->k; cyc += in->k; } while (0)
#define REG16(n) ((uint32_t)(d[n] | d[(n) + 1] << 8))
#define SET16(n, v) do { const uint32_t w_ = (v); d[n] = (uint8_t)w_; d[(n) + 1] = (uint8_t)(w_ >> 8); } while (0)
#define ENABLE_INTERRUPTS() do { if (!(s & FI) && interruptWaiting(a)) { a->inhibit = 1; a->nextCheck = nc = cyc; } s |= FI; } while (0)

check:
    if ((int32_t)(cyc - a->nextCheck) >= 0) {
        const uint32_t before = cyc;
        const bool wasAsleep = a->sleeping;
        SYNC_OUT();
        service(a);
        cyc = a->cyc; GOTO(a->pc); s = d[SREG];
        if (wasAsleep) a->awake -= cyc - before;  // time skipped asleep
        if ((int32_t)(cyc - a->stop) >= 0) goto done;
        if (a->sleeping) goto check;
    }
    nc = a->nextCheck;
    NEXT();

    // ---- arithmetic and logic ----
op_nop: cyc += 1; FAST();
op_wrap: ip = code; cyc += 1; NEXT();
op_movw: d[in->a] = d[in->b]; d[in->a + 1] = d[in->b + 1]; cyc += 1; FAST();
op_muls: {
        const uint32_t u = (uint16_t)((int8_t)d[in->a] * (int8_t)d[in->b]);
        SET16(0, u); s = (s & ~(uint32_t)(FC | FZ)) | u >> 15 | (u == 0) << 1;
        cyc += 2; FAST();
    }
op_mulx: {  // MULSU, FMUL, FMULS, FMULSU
        int32_t r;
        switch (in->k) {
            case 0x00: r = (int8_t)d[in->a] * (int32_t)d[in->b]; break;
            case 0x08: r = (int32_t)d[in->a] * (int32_t)d[in->b]; break;
            case 0x80: r = (int8_t)d[in->a] * (int8_t)d[in->b]; break;
            default: r = (int8_t)d[in->a] * (int32_t)d[in->b]; break;
        }
        uint32_t u = (uint16_t)r;
        const uint32_t c = u >> 15;
        if (in->k & 0x08) u = (u << 1) & 0xFFFF;
        SET16(0, u); s = (s & ~(uint32_t)(FC | FZ)) | c | (u == 0) << 1;
        cyc += 2; FAST();
    }
op_mul: {
        const uint32_t u = (uint32_t)d[in->a] * d[in->b];
        SET16(0, u); s = (s & ~(uint32_t)(FC | FZ)) | u >> 15 | (u == 0) << 1;
        cyc += 2; FAST();
    }
op_add: { const uint32_t x = d[in->a], y = d[in->b], r = x + y; d[in->a] = (uint8_t)r; s = flagsAdd(s, x, y, r); cyc += 1; FAST(); }
op_adc: { const uint32_t x = d[in->a], y = d[in->b], r = x + y + (s & 1); d[in->a] = (uint8_t)r; s = flagsAdd(s, x, y, r); cyc += 1; FAST(); }
op_sub: { const uint32_t x = d[in->a], y = d[in->b], r = x - y; d[in->a] = (uint8_t)r; s = flagsSub(s, x, y, r, false); cyc += 1; FAST(); }
op_sbc: { const uint32_t x = d[in->a], y = d[in->b], r = x - y - (s & 1); d[in->a] = (uint8_t)r; s = flagsSub(s, x, y, r, true); cyc += 1; FAST(); }
op_cp: { const uint32_t x = d[in->a], y = d[in->b]; s = flagsSub(s, x, y, x - y, false); cyc += 1; FAST(); }
op_cpc: { const uint32_t x = d[in->a], y = d[in->b]; s = flagsSub(s, x, y, x - y - (s & 1), true); cyc += 1; FAST(); }
op_cpse: cyc += 1; if (d[in->a] == d[in->b]) SKIP(); NEXT();
op_and: { const uint32_t r = d[in->a] & d[in->b]; d[in->a] = (uint8_t)r; s = flagsLogic(s, r); cyc += 1; FAST(); }
op_eor: { const uint32_t r = d[in->a] ^ d[in->b]; d[in->a] = (uint8_t)r; s = flagsLogic(s, r); cyc += 1; FAST(); }
op_or: { const uint32_t r = d[in->a] | d[in->b]; d[in->a] = (uint8_t)r; s = flagsLogic(s, r); cyc += 1; FAST(); }
op_mov: d[in->a] = d[in->b]; cyc += 1; FAST();
op_cpi: { const uint32_t x = d[in->a], y = in->b; s = flagsSub(s, x, y, x - y, false); cyc += 1; FAST(); }
op_sbci: { const uint32_t x = d[in->a], y = in->b, r = x - y - (s & 1); d[in->a] = (uint8_t)r; s = flagsSub(s, x, y, r, true); cyc += 1; FAST(); }
op_subi: { const uint32_t x = d[in->a], y = in->b, r = x - y; d[in->a] = (uint8_t)r; s = flagsSub(s, x, y, r, false); cyc += 1; FAST(); }
op_ori: { const uint32_t r = d[in->a] | in->b; d[in->a] = (uint8_t)r; s = flagsLogic(s, r); cyc += 1; FAST(); }
op_andi: { const uint32_t r = d[in->a] & in->b; d[in->a] = (uint8_t)r; s = flagsLogic(s, r); cyc += 1; FAST(); }
op_ldi: d[in->a] = in->b; cyc += 1; FAST();
op_adiw: {
        const uint32_t x = REG16(in->a), r = (x + in->b) & 0xFFFF;
        const uint32_t c = (~r & x) >> 15, v = (r & ~x) >> 15 & 1, n = r >> 15;
        s = (s & (FI | FT | FH)) | c | v << 3 | n << 2 | (n ^ v) << 4 | (r == 0) << 1;
        SET16(in->a, r); cyc += 2; FAST();
    }
op_sbiw: {
        const uint32_t x = REG16(in->a), r = (x - in->b) & 0xFFFF;
        const uint32_t c = (r & ~x) >> 15 & 1, v = (~r & x) >> 15, n = r >> 15;
        s = (s & (FI | FT | FH)) | c | v << 3 | n << 2 | (n ^ v) << 4 | (r == 0) << 1;
        SET16(in->a, r); cyc += 2; FAST();
    }

    // ---- pairs: 16-bit arithmetic as avr-gcc writes it, low byte then high ----
    // Only the high byte's flags survive (with Z covering both bytes for the
    // subtracting kinds), so the low byte needs just its carry and zero.
#define LOW_ADD(yl, c0) const Ins* hi = ip++; const uint32_t xl = d[in->a], t = xl + (yl) + (c0); d[in->a] = (uint8_t)t
#define HIGH_ADD(yh) do { const uint32_t xh = d[hi->a], y_ = (yh), r = xh + y_ + (t >> 8); d[hi->a] = (uint8_t)r; \
        s = flagsAdd(s, xh, y_, r); cyc += 2; } while (0)
#define LOW_SUB(yl, c0, keep) const Ins* hi = ip++; const uint32_t xl = d[in->a], t = xl - (yl) - (c0); \
        { const uint32_t z_ = (keep) ? ((t & 0xFF) == 0) & (s >> 1) : ((t & 0xFF) == 0); s = (s & ~(uint32_t)FZ) | z_ << 1; }
#define HIGH_SUB(yh, store) do { const uint32_t xh = d[hi->a], y_ = (yh), r = xh - y_ - (t >> 8 & 1); \
        if (store) d[hi->a] = (uint8_t)r; s = flagsSub(s, xh, y_, r, true); cyc += 2; } while (0)
op_add16: { LOW_ADD(d[in->b], 0); HIGH_ADD(d[hi->b]); FAST(); }
op_adc16: { LOW_ADD(d[in->b], s & 1); HIGH_ADD(d[hi->b]); FAST(); }
op_sub16: { LOW_SUB(d[in->b], 0, false); d[in->a] = (uint8_t)t; HIGH_SUB(d[hi->b], true); FAST(); }
op_sbc16: { LOW_SUB(d[in->b], s & 1, true); d[in->a] = (uint8_t)t; HIGH_SUB(d[hi->b], true); FAST(); }
op_subi16: { LOW_SUB(in->b, 0, false); d[in->a] = (uint8_t)t; HIGH_SUB(hi->b, true); FAST(); }
op_sbci16: { LOW_SUB(in->b, s & 1, true); d[in->a] = (uint8_t)t; HIGH_SUB(hi->b, true); FAST(); }
op_cp16: { LOW_SUB(d[in->b], 0, false); HIGH_SUB(d[hi->b], false); FAST(); }
op_cpc16: { LOW_SUB(d[in->b], s & 1, true); HIGH_SUB(d[hi->b], false); FAST(); }
op_cpi16: { LOW_SUB(in->b, 0, false); HIGH_SUB(d[hi->b], false); FAST(); }
op_pushn: {  // a run of pushes (function prologues)
        uint32_t sp = getSp(d);
        const uint32_t n = in->k;
        for (uint32_t j = 0; j < n; ++j) { if (sp < DATA_END) d[sp] = d[in[j].a]; sp = (sp - 1) & 0xFFFF; }
        setSp(d, (uint16_t)sp); ip = in + n; cyc += 2 * n; FAST();
    }
op_popn: {
        uint32_t sp = getSp(d);
        const uint32_t n = in->k;
        for (uint32_t j = 0; j < n; ++j) { sp = (sp + 1) & 0xFFFF; d[in[j].a] = sp < DATA_END ? d[sp] : 0; }
        setSp(d, (uint16_t)sp); ip = in + n; cyc += 2 * n; FAST();
    }

    // ---- loads and stores ----
op_ldd: { uint32_t v; READ(REG16(in->k) + in->b, v); d[in->a] = (uint8_t)v; cyc += 2; FAST(); }
op_std: WRITE(REG16(in->k) + in->b, d[in->a]); cyc += 2; NEXT();
op_lds: { uint32_t v; READ(in->k, v); d[in->a] = (uint8_t)v; ++ip; cyc += 2; FAST(); }
op_lds_ram: d[in->a] = d[in->k]; ++ip; cyc += 2; FAST();
ld_zp: { const uint32_t z = REG16(30); uint32_t v; READ(z, v); SET16(30, z + 1); d[in->a] = (uint8_t)v; cyc += 2; FAST(); }
ld_mz: { const uint32_t z = (REG16(30) - 1) & 0xFFFF; SET16(30, z); uint32_t v; READ(z, v); d[in->a] = (uint8_t)v; cyc += 2; FAST(); }
ld_yp: { const uint32_t y = REG16(28); uint32_t v; READ(y, v); SET16(28, y + 1); d[in->a] = (uint8_t)v; cyc += 2; FAST(); }
ld_my: { const uint32_t y = (REG16(28) - 1) & 0xFFFF; SET16(28, y); uint32_t v; READ(y, v); d[in->a] = (uint8_t)v; cyc += 2; FAST(); }
ld_x: { uint32_t v; READ(REG16(26), v); d[in->a] = (uint8_t)v; cyc += 2; FAST(); }
ld_xp: { const uint32_t x = REG16(26); uint32_t v; READ(x, v); SET16(26, x + 1); d[in->a] = (uint8_t)v; cyc += 2; FAST(); }
ld_mx: { const uint32_t x = (REG16(26) - 1) & 0xFFFF; SET16(26, x); uint32_t v; READ(x, v); d[in->a] = (uint8_t)v; cyc += 2; FAST(); }
op_lpm: d[in->a] = PROGRAM_BYTE(REG16(30)); cyc += 3; FAST();
op_lpmp: { const uint32_t z = REG16(30); const uint8_t v = PROGRAM_BYTE(z); SET16(30, z + 1); d[in->a] = v; cyc += 3; FAST(); }
op_lpm0: d[0] = PROGRAM_BYTE(REG16(30)); cyc += 3; FAST();
op_pop: { const uint32_t sp = (getSp(d) + 1) & 0xFFFF; setSp(d, (uint16_t)sp); d[in->a] = sp < DATA_END ? d[sp] : 0; cyc += 2; FAST(); }
op_sts: WRITE(in->k, d[in->a]); ++ip; cyc += 2; NEXT();
op_sts_ram: d[in->k] = d[in->a]; ++ip; cyc += 2; FAST();
st_zp: { const uint32_t v = d[in->a], z = REG16(30); WRITE(z, v); SET16(30, z + 1); cyc += 2; NEXT(); }
st_mz: { const uint32_t v = d[in->a], z = (REG16(30) - 1) & 0xFFFF; SET16(30, z); WRITE(z, v); cyc += 2; NEXT(); }
st_yp: { const uint32_t v = d[in->a], y = REG16(28); WRITE(y, v); SET16(28, y + 1); cyc += 2; NEXT(); }
st_my: { const uint32_t v = d[in->a], y = (REG16(28) - 1) & 0xFFFF; SET16(28, y); WRITE(y, v); cyc += 2; NEXT(); }
st_x: { const uint32_t v = d[in->a]; WRITE(REG16(26), v); cyc += 2; NEXT(); }
st_xp: { const uint32_t v = d[in->a], x = REG16(26); WRITE(x, v); SET16(26, x + 1); cyc += 2; NEXT(); }
st_mx: { const uint32_t v = d[in->a], x = (REG16(26) - 1) & 0xFFFF; SET16(26, x); WRITE(x, v); cyc += 2; NEXT(); }
op_push: { const uint32_t sp = getSp(d); if (sp < DATA_END) d[sp] = d[in->a]; setSp(d, (uint16_t)(sp - 1)); cyc += 2; FAST(); }

    // ---- one operand ----
op_com: { const uint32_t r = ~(uint32_t)d[in->a] & 0xFF; d[in->a] = (uint8_t)r; s = flagsLogic(s, r) | FC; cyc += 1; FAST(); }
op_neg: {
        const uint32_t x = d[in->a], r = (0 - x) & 0xFF;
        const uint32_t v = r == 0x80, n = r >> 7;
        s = (s & (FI | FT)) | (r != 0) | ((r | x) << 2 & FH) | v << 3 | n << 2 | (n ^ v) << 4 | (r == 0) << 1;
        d[in->a] = (uint8_t)r; cyc += 1; FAST();
    }
op_swap: { const uint32_t x = d[in->a]; d[in->a] = (uint8_t)(x << 4 | x >> 4); cyc += 1; FAST(); }
op_inc: {
        const uint32_t r = (d[in->a] + 1U) & 0xFF, v = r == 0x80, n = r >> 7;
        s = (s & (FI | FT | FH | FC)) | v << 3 | n << 2 | (n ^ v) << 4 | (r == 0) << 1;
        d[in->a] = (uint8_t)r; cyc += 1; FAST();
    }
op_dec: {
        const uint32_t r = (d[in->a] - 1U) & 0xFF, v = r == 0x7F, n = r >> 7;
        s = (s & (FI | FT | FH | FC)) | v << 3 | n << 2 | (n ^ v) << 4 | (r == 0) << 1;
        d[in->a] = (uint8_t)r; cyc += 1; FAST();
    }
op_asr: { const uint32_t x = d[in->a], r = x >> 1 | (x & 0x80); d[in->a] = (uint8_t)r; s = flagsShift(s, x, r); cyc += 1; FAST(); }
op_lsr: { const uint32_t x = d[in->a], r = x >> 1; d[in->a] = (uint8_t)r; s = flagsShift(s, x, r); cyc += 1; FAST(); }
op_ror: { const uint32_t x = d[in->a], r = x >> 1 | (s & 1) << 7; d[in->a] = (uint8_t)r; s = flagsShift(s, x, r); cyc += 1; FAST(); }
op_bset: s |= in->a; cyc += 1; FAST();
op_bclr: s &= ~(uint32_t)in->a; cyc += 1; FAST();
op_sei: ENABLE_INTERRUPTS(); cyc += 1; NEXT();
op_bld: d[in->a] = (uint8_t)((d[in->a] & ~(1U << in->b)) | (s >> 6 & 1) << in->b); cyc += 1; FAST();
op_bst: s = (s & ~(uint32_t)FT) | (d[in->a] >> in->b & 1U) << 6; cyc += 1; FAST();

    // ---- I/O ----
op_cbi: a->cyc = cyc; ioBit(a, in->a, in->b, false); if ((int32_t)(a->nextCheck - nc) < 0) nc = a->nextCheck; cyc += 2; NEXT();
op_sbi: a->cyc = cyc; ioBit(a, in->a, in->b, true); if ((int32_t)(a->nextCheck - nc) < 0) nc = a->nextCheck; cyc += 2; NEXT();
op_sbic: { uint32_t v; READ(in->a, v); cyc += 1; if (!(v >> in->b & 1)) SKIP(); NEXT(); }
op_sbis: { uint32_t v; READ(in->a, v); cyc += 1; if (v >> in->b & 1) SKIP(); NEXT(); }
op_in: { a->cyc = cyc; d[in->a] = ioRead(a, in->b); cyc += 1; FAST(); }
op_in_plain: d[in->a] = d[in->b]; cyc += 1; FAST();
op_in_sreg: d[in->a] = (uint8_t)s; cyc += 1; FAST();
op_out: a->cyc = cyc; ioWrite(a, in->b, d[in->a]); if ((int32_t)(a->nextCheck - nc) < 0) nc = a->nextCheck; cyc += 1; NEXT();
op_out_plain: d[in->b] = d[in->a]; cyc += 1; FAST();
op_out_sreg: {
        const uint32_t v = d[in->a];
        if ((v & ~s & FI) && interruptWaiting(a)) { a->inhibit = 1; a->nextCheck = nc = cyc; }
        s = v; cyc += 1; NEXT();
    }

    // ---- jumps and skips ----
op_sbrc: cyc += 1; if (!(d[in->a] & in->b)) SKIP(); NEXT();
op_sbrs: cyc += 1; if (d[in->a] & in->b) SKIP(); NEXT();
op_rjmp: ip = code + in->k; cyc += 2; NEXT();
op_rcall: pushPc(a, (uint16_t)PC); ip = code + in->k; cyc += 3; NEXT();
op_brbs: if (s & in->a) { ip = code + in->k; cyc += 2; } else cyc += 1; NEXT();
op_brbc: if (!(s & in->a)) { ip = code + in->k; cyc += 2; } else cyc += 1; NEXT();
op_jmp: ip = code + in->k; cyc += 3; NEXT();
op_call: pushPc(a, (uint16_t)(PC + 1)); ip = code + in->k; cyc += 4; NEXT();
op_ijmp: GOTO(REG16(30)); cyc += 2; NEXT();
op_icall: pushPc(a, (uint16_t)PC); GOTO(REG16(30)); cyc += 3; NEXT();
op_ret: GOTO(popPc(d)); cyc += 4; NEXT();
op_reti: GOTO(popPc(d)); ENABLE_INTERRUPTS(); cyc += 4; NEXT();
op_sleep:
    cyc += 1;
    if (d[SMCR] & 1) { a->sleeping = 1; a->nextCheck = nc = cyc; }
    NEXT();

    // ---- libgcc's division routines, run natively (see NATIVE in translate) ----
    // Results and scratch registers are left as the routine leaves them; a
    // zero divisor gives what its loop gives (all ones, remainder = dividend).
op_div16: {  // __udivmodhi4: r25:r24 / r23:r22 -> quotient r23:r22, remainder r25:r24
        const uint32_t n = REG16(24), dv = REG16(22);
        const uint32_t q = dv ? n / dv : 0xFFFF, r = dv ? n % dv : n;
        SET16(22, q); SET16(24, r); SET16(26, r); d[21] = 0;
        s = flagsLogic(s, q >> 8) | FC;
        GOTO(popPc(d)); cyc += 210; NEXT();
    }
op_div32: {  // __udivmodsi4: r25..r22 / r21..r18 -> quotient r21..r18, remainder r25..r22
        const uint32_t n = REG16(22) | REG16(24) << 16, dv = REG16(18) | REG16(20) << 16;
        const uint32_t q = dv ? n / dv : 0xFFFFFFFFU, r = dv ? n % dv : n;
        SET16(18, q); SET16(20, q >> 16); SET16(22, r); SET16(24, r >> 16); SET16(26, r); SET16(30, r >> 16);
        d[1] = 0;
        s = flagsLogic(s, q >> 24) | FC;
        GOTO(popPc(d)); cyc += 640; NEXT();
    }
op_div64: {  // __udivmod64: r25..r18 / r17..r10 -> r25..r18: the remainder if T is set, else the quotient
        uint64_t n = 0, dv = 0;
        for (int j = 7; j >= 0; --j) { n = n << 8 | d[18 + j]; dv = dv << 8 | d[10 + j]; }
        const uint64_t q = dv ? n / dv : ~0ULL, r = dv ? n % dv : n;
        static const uint8_t REMAINDER[8] = {8, 9, 30, 31, 28, 29, 26, 27};
        for (int j = 0; j < 8; ++j) d[REMAINDER[j]] = (uint8_t)(r >> (8 * j));
        const uint64_t out = s & FT ? r : q;
        for (int j = 0; j < 8; ++j) d[18 + j] = (uint8_t)(out >> (8 * j));
        if (s & FT) d[0] = (uint8_t)(d[0] << 1);
        d[1] = 0;
        // About 30 cycles a bit; the routine skips the dividend's leading zero bytes.
        uint32_t bits = 64;
        for (int j = 7; j > 0 && !(n >> (8 * j) & 0xFF); --j) bits -= 8;
        GOTO(popPc(d)); cyc += 60 + 30 * bits; NEXT();
    }

done:
    SYNC_OUT();
    a->awake += a->stop - start;
    a->busy = cycles ? (unsigned)((uint64_t)a->awake * 100 / cycles) : 0;
    if (a->busy > 100) a->busy = 100;

    // The speaker: a timer toggling its pin, or the program flipping it.
    unsigned hz = 0;
    const Timer* t3 = &a->timer[TIMER3];
    const Timer* t4 = &a->timer[TIMER4];
    if ((d[T3BASE] >> 6) == 1 && (d[DDRC] & 0x40) && t3->period && !t3->updown)
        hz = INK_AVR_HZ / (2U * (t3->period << t3->shift));
    else if ((d[TCCR4A] >> 6) == 1 && (d[DDRC] & 0x80) && t4->period)
        hz = INK_AVR_HZ / (2U * (t4->period << t4->shift));
    else if (a->edges >= 3 && a->edgeLast != a->edgeFirst)
        hz = (unsigned)((uint64_t)(a->edges - 1) * INK_AVR_HZ / (2ULL * (a->edgeLast - a->edgeFirst)));
    a->toneHz = hz >= 30 && hz <= 10000 ? hz : 0;

    // A game that never finishes a whole screen (page mode): show it as is.
    if (a->oled.sinceFrame < 255 && ++a->oled.sinceFrame > 3) memcpy(a->shown, a->oled.ram, sizeof(a->shown));
#undef PC
#undef PROGRAM_BYTE
#undef GOTO
#undef ENABLE_INTERRUPTS
#undef LOW_ADD
#undef HIGH_ADD
#undef LOW_SUB
#undef HIGH_SUB
#undef SYNC_OUT
#undef READ
#undef WRITE
#undef PUSH
#undef SKIP
#undef NEXT
#undef FAST
#undef JUMP
#undef RD5
#undef RR5
#undef IMM_RD
#undef IMM_K
#undef DISP
#undef REG16
#undef SET16
}

// ---- loading ------------------------------------------------------------------------
static int hexDigit(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// Fills `flash` (32 KB, erased) and sets `top` past the highest byte written.
static const char* parseHex(const uint8_t* t, size_t n, uint8_t* flash, uint32_t* top) {
    size_t i = 0;
    *top = 0;
    uint32_t base = 0;
    bool any = false;
    while (i < n) {
        const uint8_t c = t[i];
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') { ++i; continue; }
        if (c != ':') return "Not an Intel HEX file";
        ++i;
        uint8_t rec[260];
        size_t len = 0;
        while (i + 1 < n && hexDigit(t[i]) >= 0 && hexDigit(t[i + 1]) >= 0) {
            if (len == sizeof(rec)) return "HEX record too long";
            rec[len++] = (uint8_t)(hexDigit(t[i]) << 4 | hexDigit(t[i + 1]));
            i += 2;
        }
        if (len < 5 || len != rec[0] + 5U) return "Damaged HEX record";
        uint8_t sum = 0;
        for (size_t k = 0; k < len; ++k) sum += rec[k];
        if (sum) return "HEX checksum error";
        const uint32_t addr = rec[1] << 8 | rec[2];
        switch (rec[3]) {
            case 0:
                for (unsigned k = 0; k < rec[0]; ++k) {
                    const uint32_t at = base + addr + k;
                    if (at >= 32768) return "Game is larger than 32 KB";
                    flash[at] = rec[4 + k];
                    if (at >= *top) *top = at + 1;
                }
                any = true;
                break;
            case 1: return any ? NULL : "HEX file has no program";
            case 2: base = (uint32_t)(rec[4] << 8 | rec[5]) << 4; break;
            case 4: base = (uint32_t)(rec[4] << 8 | rec[5]) << 16; break;
            default: break;  // start addresses
        }
    }
    return any ? NULL : "HEX file has no program";
}

static void reset(Avr* a) {
    memset(a->data, 0, sizeof(a->data));
    memset(&a->oled, 0, sizeof(a->oled));
    memset(a->timer, 0, sizeof(a->timer));
    memset(a->shown, 0, sizeof(a->shown));
    a->oled.colEnd = 127; a->oled.pageEnd = 7; a->oled.mode = 2;
    setSp(a->data, RAMEND);
    a->data[UDCON] = 0x01;   // USB detached
    a->data[USBCON] = 0x20;  // USB clock frozen
    a->ocr4[0] = a->ocr4[1] = a->ocr4[3] = 0; a->ocr4[2] = 0xFF;
    a->data[0xD1] = 0xFF;    // OCR4C
    const uint8_t tifr[TIMERS] = {TIFR0, TIFR1, TIFR3, TIFR4}, timsk[TIMERS] = {TIMSK0, TIMSK1, TIMSK3, TIMSK4};
    for (int i = 0; i < TIMERS; ++i) {
        a->timer[i].tifr = tifr[i]; a->timer[i].timsk = timsk[i];
        tconf(a, i);
        tnext(a, &a->timer[i]);
    }
    a->pc = 0; a->sleeping = 0; a->inhibit = 0;
    a->spiBusy = 0; a->spif = 0; a->toneHz = 0; a->edges = 0;
    a->noise = esp_random();
}

const char* inkAvrOpen(const uint8_t* hex, size_t bytes) {
    inkAvrClose();
    Avr* a = (Avr*)heap_caps_malloc(sizeof(Avr), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!a) a = (Avr*)heap_caps_malloc(sizeof(Avr), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!a) return "Not enough memory for the Arduboy";
    memset(a, 0, sizeof(*a));
    uint8_t* image = (uint8_t*)heap_caps_malloc(FLASH_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!image) { heap_caps_free(a); return "Not enough memory for the Arduboy"; }
    memset(image, 0xFF, FLASH_BYTES);  // erased flash
    uint32_t top = 0;
    const char* error = parseHex(hex, bytes, image, &top);
    if (error) { heap_caps_free(image); heap_caps_free(a); return error; }
    a->flashBytes = (top + 255) & ~255U;
    a->flashWords = a->flashBytes / 2;
    // Two sentinel words follow the program: running into them goes back to
    // 0, as running through erased flash does (its skips wrap around).
    const size_t allocated = a->flashBytes + 2 * sizeof(uint16_t);
    a->flash = (uint16_t*)heap_caps_malloc(allocated, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!a->flash) a->flash = (uint16_t*)heap_caps_malloc(allocated, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (a->flash) {
        memcpy(a->flash, image, a->flashBytes);
        a->flash[a->flashWords] = a->flash[a->flashWords + 1] = SENTINEL;
    }
    heap_caps_free(image);
    if (!a->flash) { heap_caps_free(a); return "Not enough memory for the Arduboy"; }
    a->code = heap_caps_malloc((a->flashWords + 2) * sizeof(Ins), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!a->code) { heap_caps_free(a->flash); heap_caps_free(a); return "Not enough memory for the Arduboy"; }
    translate((Ins*)a->code, a->flash, a->flashWords);
    memset(a->eeprom, 0xFF, sizeof(a->eeprom));  // erased, until Inkade loads the save
    reset(a);
    A = a;
    return NULL;
}

void inkAvrClose(void) {
    if (A) { heap_caps_free(A->code); heap_caps_free(A->flash); heap_caps_free(A); }
    A = NULL;
}

void inkAvrPixels(uint8_t* out) {
    const Avr* a = A;
    if (!a) { memset(out, 0, 128 * 64); return; }
    const Oled* o = &a->oled;
    if (!o->on) { memset(out, 0, 128 * 64); return; }
    if (o->allOn) { memset(out, 1, 128 * 64); return; }
    // Arduboy2 sets A1 (segment remap) and C8 (COM scan reversed): upright.
    for (int y = 0; y < 64; ++y) {
        const int row = ((o->comFlip ? y : 63 - y) + o->startLine + o->offset) & 63;
        const uint8_t* line = a->shown + (row >> 3) * 128;
        const uint8_t bit = row & 7;
        for (int x = 0; x < 128; ++x)
            *out++ = ((line[o->remap ? x : 127 - x] >> bit) & 1) ^ o->invert;
    }
}

uint8_t* inkAvrEeprom(size_t* bytes) {
    *bytes = A ? sizeof(A->eeprom) : 0;
    return A ? A->eeprom : NULL;
}

unsigned inkAvrToneHz(void) { return A ? A->toneHz : 0; }
unsigned inkAvrBusyPercent(void) { return A ? A->busy : 0; }
#endif
