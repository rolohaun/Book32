// Display Library for SPI e-paper panels from Dalian Good Display and boards from Waveshare.
// Requires HW SPI and Adafruit_GFX. Caution: the e-paper panels require 3.3V supply AND data lines!
//
// based on Demo Example from Good Display:
// Panel: GDEW075T7 : http://www.e-paper-display.com/products_detail/productId=456.html
// Controller: GD7965 : http://www.e-paper-display.com/download_detail/downloadsId=821.html
//
// Author: Jean-Marc Zingg
//
// Version: see library.properties
//
// Library: https://github.com/ZinggJM/GxEPD2
//
// Modified for InkDeck from GxEPD2 1.6.7 GxEPD2_750_T7 (GPL-3.0): renamed,
// with shorter partial-update LUT phases for faster Book32 page turns and a
// forced-temperature fast full update (as in GxEPD2_750_GDEY075T7).

#include "GxEPD2_750_T7_Fast.h"

GxEPD2_750_T7_Fast::GxEPD2_750_T7_Fast(int16_t cs, int16_t dc, int16_t rst, int16_t busy) :
  GxEPD2_EPD(cs, dc, rst, busy, LOW, 10000000, WIDTH, HEIGHT, panel, hasColor, hasPartialUpdate, hasFastPartialUpdate)
{
}

void GxEPD2_750_T7_Fast::clearScreen(uint8_t value)
{
  writeScreenBuffer(value);
  refresh(true);
  writeScreenBuffer(value);
}

void GxEPD2_750_T7_Fast::writeScreenBuffer(uint8_t value)
{
  _initial_write = false; // initial full screen buffer clean done
  if (!_using_partial_mode) _Init_Part();
  _fillPlane(0x13, value); // set current
  if (_initial_refresh)
  {
    _fillPlane(0x10, 0xFF); // preset previous, 0xFF is white
  }
}

void GxEPD2_750_T7_Fast::_fillPlane(uint8_t command, uint8_t value)
{
  uint8_t row[WIDTH / 8];
  memset(row, value, sizeof(row));
  _writeCommand(command);
  _startTransfer();
  for (uint16_t y = 0; y < HEIGHT; y++) _pSPIx->writeBytes(row, sizeof(row));
  _endTransfer();
}

// InkDeck: rows of a bitmap in whole SPI blocks. GxEPD2 sends every byte as a
// transaction of its own, which took about three times as long per frame.
void GxEPD2_750_T7_Fast::_sendRows(const uint8_t* first, int32_t pitch, uint16_t rowBytes, uint16_t rows, bool invert)
{
  _startTransfer();
  if (!invert && pitch == rowBytes) _pSPIx->writeBytes(first, uint32_t(rowBytes) * rows);
  else
  {
    uint8_t row[WIDTH / 8];
    for (uint16_t y = 0; y < rows; y++, first += pitch)
    {
      if (!invert) { _pSPIx->writeBytes(first, rowBytes); continue; }
      for (uint16_t j = 0; j < rowBytes; j++) row[j] = ~first[j];
      _pSPIx->writeBytes(row, rowBytes);
    }
  }
  _endTransfer();
}

void GxEPD2_750_T7_Fast::writeImage(const uint8_t bitmap[], int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (_initial_write) writeScreenBuffer(); // initial full screen buffer clean
  delay(1); // yield() to avoid WDT on ESP8266 and ESP32
  uint16_t wb = (w + 7) / 8; // width bytes, bitmaps are padded
  x -= x % 8; // byte boundary
  w = wb * 8; // byte boundary
  int16_t x1 = x < 0 ? 0 : x; // limit
  int16_t y1 = y < 0 ? 0 : y; // limit
  int16_t w1 = x + w < int16_t(WIDTH) ? w : int16_t(WIDTH) - x; // limit
  int16_t h1 = y + h < int16_t(HEIGHT) ? h : int16_t(HEIGHT) - y; // limit
  int16_t dx = x1 - x;
  int16_t dy = y1 - y;
  w1 -= dx;
  h1 -= dy;
  if ((w1 <= 0) || (h1 <= 0)) return;
  if (!_using_partial_mode) _Init_Part();
  _writeCommand(0x91); // partial in
  _setPartialRamArea(x1, y1, w1, h1);
  _writeCommand(0x13);
  (void)pgm; // program memory reads like any other on the ESP32
  // use wb, h of bitmap for index!
  const int32_t row0 = mirror_y ? h - 1 - dy : dy;
  _sendRows(bitmap + dx / 8 + row0 * wb, mirror_y ? -int32_t(wb) : int32_t(wb), w1 / 8, h1, invert);
  _writeCommand(0x92); // partial out
  delay(1); // yield() to avoid WDT on ESP8266 and ESP32
}

void GxEPD2_750_T7_Fast::writeImagePart(const uint8_t bitmap[], int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
                                   int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (_initial_write) writeScreenBuffer(); // initial full screen buffer clean
  delay(1); // yield() to avoid WDT on ESP8266 and ESP32
  if ((w_bitmap < 0) || (h_bitmap < 0) || (w < 0) || (h < 0)) return;
  if ((x_part < 0) || (x_part >= w_bitmap)) return;
  if ((y_part < 0) || (y_part >= h_bitmap)) return;
  uint16_t wb_bitmap = (w_bitmap + 7) / 8; // width bytes, bitmaps are padded
  x_part -= x_part % 8; // byte boundary
  w = w_bitmap - x_part < w ? w_bitmap - x_part : w; // limit
  h = h_bitmap - y_part < h ? h_bitmap - y_part : h; // limit
  x -= x % 8; // byte boundary
  w = 8 * ((w + 7) / 8); // byte boundary, bitmaps are padded
  int16_t x1 = x < 0 ? 0 : x; // limit
  int16_t y1 = y < 0 ? 0 : y; // limit
  int16_t w1 = x + w < int16_t(WIDTH) ? w : int16_t(WIDTH) - x; // limit
  int16_t h1 = y + h < int16_t(HEIGHT) ? h : int16_t(HEIGHT) - y; // limit
  int16_t dx = x1 - x;
  int16_t dy = y1 - y;
  w1 -= dx;
  h1 -= dy;
  if ((w1 <= 0) || (h1 <= 0)) return;
  if (!_using_partial_mode) _Init_Part();
  _writeCommand(0x91); // partial in
  _setPartialRamArea(x1, y1, w1, h1);
  _writeCommand(0x13);
  (void)pgm;
  // use wb_bitmap, h_bitmap of bitmap for index!
  const int32_t row0 = mirror_y ? h_bitmap - 1 - (y_part + dy) : y_part + dy;
  _sendRows(bitmap + x_part / 8 + dx / 8 + row0 * wb_bitmap, mirror_y ? -int32_t(wb_bitmap) : int32_t(wb_bitmap),
            w1 / 8, h1, invert);
  _writeCommand(0x92); // partial out
  delay(1); // yield() to avoid WDT on ESP8266 and ESP32
}

void GxEPD2_750_T7_Fast::writeImage(const uint8_t* black, const uint8_t* color, int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (black)
  {
    writeImage(black, x, y, w, h, invert, mirror_y, pgm);
  }
}

void GxEPD2_750_T7_Fast::writeImagePart(const uint8_t* black, const uint8_t* color, int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
                                   int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (black)
  {
    writeImagePart(black, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
  }
}

void GxEPD2_750_T7_Fast::writeNative(const uint8_t* data1, const uint8_t* data2, int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  if (data1)
  {
    writeImage(data1, x, y, w, h, invert, mirror_y, pgm);
  }
}

void GxEPD2_750_T7_Fast::drawImage(const uint8_t bitmap[], int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeImage(bitmap, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
  writeImage(bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750_T7_Fast::drawImagePart(const uint8_t bitmap[], int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
                                  int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeImagePart(bitmap, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
  writeImagePart(bitmap, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750_T7_Fast::drawImage(const uint8_t* black, const uint8_t* color, int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeImage(black, color, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
  writeImage(black, color, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750_T7_Fast::drawImagePart(const uint8_t* black, const uint8_t* color, int16_t x_part, int16_t y_part, int16_t w_bitmap, int16_t h_bitmap,
                                  int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeImagePart(black, color, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
  writeImagePart(black, color, x_part, y_part, w_bitmap, h_bitmap, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750_T7_Fast::drawNative(const uint8_t* data1, const uint8_t* data2, int16_t x, int16_t y, int16_t w, int16_t h, bool invert, bool mirror_y, bool pgm)
{
  writeNative(data1, data2, x, y, w, h, invert, mirror_y, pgm);
  refresh(x, y, w, h);
  writeNative(data1, data2, x, y, w, h, invert, mirror_y, pgm);
}

void GxEPD2_750_T7_Fast::refresh(bool partial_update_mode)
{
  if (partial_update_mode) refresh(0, 0, WIDTH, HEIGHT);
  else
  {
    if (_using_partial_mode) _Init_Full();
    _Update_Full();
    _initial_refresh = false; // initial full update done
    _grayHeld = false;        // a full refresh clears any grays
  }
}

void GxEPD2_750_T7_Fast::refresh(int16_t x, int16_t y, int16_t w, int16_t h)
{
  if (_initial_refresh) return refresh(false); // initial update needs be full update
  // A whole new screen over pulsed grays: full refresh (see setGrayHeld).
  if (_grayHeld && x <= 0 && y <= 0 && x + w >= int16_t(WIDTH) && y + h >= int16_t(HEIGHT)) return refresh(false);
  // intersection with screen
  int16_t w1 = x < 0 ? w + x : w; // reduce
  int16_t h1 = y < 0 ? h + y : h; // reduce
  int16_t x1 = x < 0 ? 0 : x; // limit
  int16_t y1 = y < 0 ? 0 : y; // limit
  w1 = x1 + w1 < int16_t(WIDTH) ? w1 : int16_t(WIDTH) - x1; // limit
  h1 = y1 + h1 < int16_t(HEIGHT) ? h1 : int16_t(HEIGHT) - y1; // limit
  if ((w1 <= 0) || (h1 <= 0)) return; 
  // make x1, w1 multiple of 8
  w1 += x1 % 8;
  if (w1 % 8 > 0) w1 += 8 - w1 % 8;
  x1 -= x1 % 8;
  if (!_using_partial_mode) _Init_Part();
  if (usePartialUpdateWindow) _writeCommand(0x91); // partial in
  _setPartialRamArea(x1, y1, w1, h1);
  _Update_Part();
  if (usePartialUpdateWindow) _writeCommand(0x92); // partial out
}

void GxEPD2_750_T7_Fast::powerOff(void)
{
  _PowerOff();
}

void GxEPD2_750_T7_Fast::hibernate()
{
  _PowerOff();
  if (_rst >= 0)
  {
    _writeCommand(0x07); // deep sleep
    _writeData(0xA5);    // check code
    _hibernating = true;
  }
}

void GxEPD2_750_T7_Fast::_setPartialRamArea(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
  uint16_t xe = (x + w - 1) | 0x0007; // byte boundary inclusive (last byte)
  uint16_t ye = y + h - 1;
  x &= 0xFFF8; // byte boundary
  _writeCommand(0x90); // partial window
  _writeData(x / 256);
  _writeData(x % 256);
  _writeData(xe / 256);
  _writeData(xe % 256);
  _writeData(y / 256);
  _writeData(y % 256);
  _writeData(ye / 256);
  _writeData(ye % 256);
  _writeData(0x01); // don't see any difference
  //_writeData(0x00); // don't see any difference
}

void GxEPD2_750_T7_Fast::_PowerOn()
{
  if (!_power_is_on)
  {
    _writeCommand(0x04);
    _waitWhileBusy("_PowerOn", power_on_time);
  }
  _power_is_on = true;
}

void GxEPD2_750_T7_Fast::_PowerOff()
{
  if (_power_is_on)
  {
    _writeCommand(0x02); // power off
    _waitWhileBusy("_PowerOff", power_off_time);
  }
  _power_is_on = false;
  _using_partial_mode = false;
}

void GxEPD2_750_T7_Fast::_InitDisplay()
{
  if (_hibernating) _reset();
  _writeCommand(0x01); // POWER SETTING
  _writeData (0x07);
  _writeData (0x07); // VGH=20V,VGL=-20V
  _writeData (0x3f); // VDH=15V
  _writeData (0x3f); // VDL=-15V
  _writeCommand(0x00); //PANEL SETTING
  _writeData(0x1f); //KW: 3f, KWR: 2F, BWROTP: 0f, BWOTP: 1f
  _writeCommand(0x61); //tres
  _writeData (WIDTH / 256); //source 800
  _writeData (WIDTH % 256);
  _writeData (HEIGHT / 256); //gate 480
  _writeData (HEIGHT % 256);
  _writeCommand(0x15);
  _writeData(0x00);
  _writeCommand(0x50); //VCOM AND DATA INTERVAL SETTING
  _writeData(0x29);    // LUTKW, N2OCP: copy new to old
  _writeData(0x07);
  _writeCommand(0x60); //TCON SETTING
  _writeData(0x22);
}

// experimental partial screen update LUTs with balanced charge
// LUTs are filled with zeroes

// InkDeck: GxEPD2 uses 30/5/30/5 (70 frames, ~1.6s). Both phases are
// shortened by the same amount so the waveform stays charge balanced
// (40 frames, ~0.9s); periodic full refreshes clear residual ghosting.
#define T1 16 // charge balance pre-phase
#define T2  4 // optional extension
#define T3 16 // color change phase (b/w)
#define T4  4 // optional extension for one color

const unsigned char GxEPD2_750_T7_Fast::lut_20_LUTC_partial[] PROGMEM =
{
  0x00, T1, T2, T3, T4, 1, // 00 00 00 00
};

const unsigned char GxEPD2_750_T7_Fast::lut_21_LUTWW_partial[] PROGMEM =
{ // 10 w
  0x00, T1, T2, T3, T4, 1, // 00 00 00 00
};

const unsigned char GxEPD2_750_T7_Fast::lut_22_LUTKW_partial[] PROGMEM =
{ // 10 w
  //0x48, T1, T2, T3, T4, 1, // 01 00 10 00
  0x5A, T1, T2, T3, T4, 1, // 01 01 10 10 more white
};

const unsigned char GxEPD2_750_T7_Fast::lut_23_LUTWK_partial[] PROGMEM =
{ // 01 b
  0x84, T1, T2, T3, T4, 1, // 10 00 01 00
  //0xA5, T1, T2, T3, T4, 1, // 10 10 01 01 more black
};

const unsigned char GxEPD2_750_T7_Fast::lut_24_LUTKK_partial[] PROGMEM =
{ // 01 b
  0x00, T1, T2, T3, T4, 1, // 00 00 00 00
};

const unsigned char GxEPD2_750_T7_Fast::lut_25_LUTBD_partial[] PROGMEM =
{
  0x00, T1, T2, T3, T4, 1, // 00 00 00 00
};

void GxEPD2_750_T7_Fast::_Init_Full()
{
  _InitDisplay();
  _writeCommand(0x00); // panel setting
  _writeData(0x1f);    // full update LUT from OTP
  _PowerOn();
  _using_partial_mode = false;
}

void GxEPD2_750_T7_Fast::_Init_Part()
{
  _InitDisplay();
  _writeCommand(0x00); //panel setting
  _writeData(hasFastPartialUpdate ? 0x3f : 0x1f); // partial update LUT from registers
  _writeCommand(0x82); // vcom_DC setting
  //_writeData (0x2C); // -2.3V same value as in OTP
  _writeData (0x26); // -2.0V
  //_writeData (0x1C); // -1.5V
  _writeCommand(0x50); // VCOM AND DATA INTERVAL SETTING
  _writeData(0x39);    // LUTBD, N2OCP: copy new to old
  _writeData(0x07);
  _writeCommand(0x20);
  _writeDataPGM(lut_20_LUTC_partial, sizeof(lut_20_LUTC_partial), 42 - sizeof(lut_20_LUTC_partial));
  _writeCommand(0x21);
  _writeDataPGM(lut_21_LUTWW_partial, sizeof(lut_21_LUTWW_partial), 42 - sizeof(lut_21_LUTWW_partial));
  _writeCommand(0x22);
  _writeDataPGM(lut_22_LUTKW_partial, sizeof(lut_22_LUTKW_partial), 42 - sizeof(lut_22_LUTKW_partial));
  _writeCommand(0x23);
  _writeDataPGM(lut_23_LUTWK_partial, sizeof(lut_23_LUTWK_partial), 42 - sizeof(lut_23_LUTWK_partial));
  _writeCommand(0x24);
  _writeDataPGM(lut_24_LUTKK_partial, sizeof(lut_24_LUTKK_partial), 42 - sizeof(lut_24_LUTKK_partial));
  _writeCommand(0x25);
  _writeDataPGM(lut_25_LUTBD_partial, sizeof(lut_25_LUTBD_partial), 42 - sizeof(lut_25_LUTBD_partial));
  _PowerOn();
  _using_partial_mode = true;
}

void GxEPD2_750_T7_Fast::_Update_Full()
{
  // InkDeck: as GxEPD2_750_GDEY075T7 does, force the temperature reading so
  // the controller selects the shorter high-temperature OTP waveform.
  if (useFastFullUpdate)
  {
    _writeCommand(0xE0); // Cascade Setting (CCSET)
    _writeData(0x02);    // TSFIX
    _writeCommand(0xE5); // Force Temperature (TSSET)
    _writeData(0x5A);    // 90
  }
  _writeCommand(0x12); //display refresh
  _waitWhileBusy("_Update_Full", full_refresh_time);
}

void GxEPD2_750_T7_Fast::_Update_Part()
{
  _writeCommand(0x12); //display refresh
  _waitWhileBusy("_Update_Part", partial_refresh_time);
}

// --- InkDeck: per-pixel pulse drive (grayscale sleep covers) -----------------

void GxEPD2_750_T7_Fast::_writePulseLut(uint8_t command, uint8_t voltages, uint8_t frames)
{
  // One group: phase A at `voltages` (2 bits: 01 VDH = black, 10 VDL = white)
  // for `frames` frames, phases B-D unused, repeat once; the rest is zero.
  uint8_t lut[42] = {voltages, frames, 0, 0, 0, 1};
  _writeCommand(command);
  _writeData(lut, sizeof(lut));
}

void GxEPD2_750_T7_Fast::pulseBegin(uint8_t frames)
{
  _InitDisplay();
  // PLL: a fast frame rate (~5 ms frames). Each refresh has ~8 frames of
  // fixed overhead, so this matters more than the drive pulse itself.
  _writeCommand(0x30);
  _writeData(0x0F);
  _writeCommand(0x00); // panel setting
  _writeData(0x3f);    // KW mode, LUTs from registers
  _writeCommand(0x82); // vcom_DC setting, as for partial updates
  _writeData(0x26);
  _writeCommand(0x50); // VCOM and data interval
  _writeData(0x39);
  _writeData(0x07);
  _writePulseLut(0x20, 0x00, frames); // LUTC: VCOM held at DC
  _writePulseLut(0x21, 0x00, frames); // LUTWW: hold
  _writePulseLut(0x22, 0x80, frames); // LUTKW: old K, new W -> VDL (white)
  _writePulseLut(0x23, 0x40, frames); // LUTWK: old W, new K -> VDH (black)
  _writePulseLut(0x24, 0x00, frames); // LUTKK: hold
  _writePulseLut(0x25, 0x00, frames); // LUTBD: border unchanged
  _using_partial_mode = true; // GxEPD2 must not reload its own LUTs meanwhile
}

void GxEPD2_750_T7_Fast::_writePlaneRows(uint8_t command, const uint8_t* plane, uint16_t rowBytes, uint16_t rows)
{
  _writeCommand(command);
  _startTransfer();
  _pSPIx->writeBytes(plane, uint32_t(rowBytes) * rows);
  _endTransfer();
}

void GxEPD2_750_T7_Fast::pulseClear()
{
  _fillPlane(0x10, 0xFF); // old
  _fillPlane(0x13, 0xFF); // new
}

void GxEPD2_750_T7_Fast::pulseStart(const uint8_t* oldPlane, const uint8_t* newPlane, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
  _PowerOn();
  _writeCommand(0x91); // partial in
  _setPartialRamArea(x, y, w, h);
  _writePlaneRows(0x10, oldPlane, w / 8, h); // old
  _writePlaneRows(0x13, newPlane, w / 8, h); // new
  // Only the data is windowed. The scan stays the whole screen's, as the
  // tones were measured (StickyGrayImage::BOOK32_TONES).
  _setPartialRamArea(0, 0, WIDTH, HEIGHT);
  _writeCommand(0x12); // display refresh
  delay(1); // the busy line needs a moment to go active
}

void GxEPD2_750_T7_Fast::pulseWait()
{
  _waitWhileBusy(nullptr, 130);
  _writeCommand(0x92); // partial out
}

void GxEPD2_750_T7_Fast::writePlanes(const uint8_t* plane)
{
  _Init_Part(); // partial waveforms back (pulseEnd reset the controller)
  _writeCommand(0x91); // partial in
  _setPartialRamArea(0, 0, WIDTH, HEIGHT);
  _writePlaneRows(0x10, plane, WIDTH / 8, HEIGHT); // old
  _writePlaneRows(0x13, plane, WIDTH / 8, HEIGHT); // new
  _writeCommand(0x92); // partial out
  _initial_write = false;
  _initial_refresh = false;
  _PowerOff();
}

void GxEPD2_750_T7_Fast::pulseEnd()
{
  _PowerOff(); // also makes the next refresh reload its waveform
  // A hardware reset restores the default frame rate (PLL), which GxEPD2's
  // own init never sets, so page turns keep their normal timing.
  _reset();
}
