# Third-Party Notices

## Inkade multi-system build (LILYGO only)

InkDeck 1.3.2 includes Game Boy / Game Boy Color and NES emulation. No Genesis
core is shipped in this release, including the earlier experimental
Gwenesis/Musashi/Marat Z80 integration. InkDeck's project license remains
AGPLv3-or-later. See LICENSE.md and COPYING.

- Nofrendo: Matthew Conte and contributors. Imported from
  https://github.com/ducalex/retro-go at commit
  `4ced120669750ca7228fd0414211430c1d923166` using `tools/import_nofrendo.py`.
  Source headers specify GNU Library General Public License version 2; its
  full text is in `lib/InkNes/COPYING.LGPL2`. The upstream `COPYING` and
  `CREDITS` are also preserved. Local changes supply memory-backed saves, bounded ROM validation,
  grayscale video, input and persistence.

Genesis emulation was removed in InkDeck 1.3.2. Its former core and license
notices remain available with the historical 1.3.1 release, but are not included
in this build. GB/GBC and NES retain their existing licenses and save formats.

No game ROMs or BIOS files are included. The tagged source and release source
archive contain the integration, vendored cores, build scripts, local patches,
and exact PlatformIO library sources used. The Arduino core/library sources
are included; the pinned Espressif toolchain and SDK are installed by PlatformIO.
Rebuilding and installing modified firmware does not require a signing key.

## InkBoy (Sticky fast display drive)

`lib/Book32_Core/InkBoyDrive.h` ports the display drive of
[InkBoy](https://github.com/kuslota/InkBoy) (main/drive_counters.c,
main/gray_plan.c, main/gray_config.h, main/gray_adaptive.h, main/gray_motion.c)
and `lib/Book32_Core/InkBoyVideo.*` ports its pacing (main/fast_display.c),
adapted to the Sticky's SSD1677.

```text
MIT License

Copyright (c) 2026 kuslota

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

InkBoy credits [PaperBoy](https://gitlab.com/zephray/paperboy) by Wenting
Zhang (Zephray) for the per-pixel driving approach; no PaperBoy code is
included.

## NimBLE-Arduino (Bluetooth gamepads, all targets)

Copyright h2zero and contributors. Source:
https://github.com/h2zero/NimBLE-Arduino version 1.4.3, Apache-2.0; the
complete license is included with the library in the release source archive.
It contains Apache Mynewt NimBLE (Apache-2.0).

## AsyncTCP-esphome

Copyright (c) 2016 Hristo Gochkov. Source: https://github.com/esphome/AsyncTCP
version 2.1.4. LGPL-3.0; the complete license is in
`lib/AsyncTCP-esphome/LICENSE`. Local changes in `AsyncTCP.cpp` deepen the
event queue and stop the lwIP thread blocking on poll events, which could
deadlock it against `async_tcp` and trip the task watchdog.

## FastEPD (LILYGO target)

Copyright (c) 2024 BitBank Software, Inc., written by Larry Bank.
Source: https://github.com/bitbank2/FastEPD at commit
`3d2a63a52f527d4b55d4d385cbdfeac98eb6b316`. Apache-2.0; the complete license
is in `lib/FastEPD/LICENSE`. Local H752-01 changes to `FastEPD.inl` preserve
the function-button input, change the unused DC GPIO and bound power-good waits.

## CrankBoy (LILYGO Game Boy / Game Boy Color app)

Source: https://github.com/CrankBoyHQ/crankboy-app at development commit
`1501ba6615997df5dd36afa17f1a2fb8813231cc`.
CrankBoy is a modified Peanut-GB core, copyright 2024-2025 CrankBoy contributors,
2018-2023 Mahyar Koshkouei, with portions from SameBoy copyright 2015-2019
Lior Halphon. Complete MIT notices are preserved in
`lib/Apps/AppPaperboy/crankboy/LICENSE` and the source headers.
The included MiniGB APU has its own MIT notice in
`lib/Apps/AppPaperboy/crankboy/minigb_apu/LICENSE`.

`tools/import_crankboy.py` records the pinned, reproducible adaptation: replace
Playdate/ARM platform glue, make unaligned memory access portable, bound small
cartridge RAM, and provide SD-backed ROM banks. InkDeck supplies display,
input, SRAM/RTC persistence and timing. Playdate UI, ARM code relocation,
scripts and save-state support are not included. The APU emulates registers
and timing but InkDeck does not output game audio. No commercial ROMs, BIOS
images or Zephray Paperboy application glue are included.

## Modos Smooth Graphics (MSG)

InkDeck's LILYGO experimental video scan mode adapts the per-pixel four-pulse
tracking approach from Wenting Zhang's MIT-licensed MSG display code:
https://gitlab.com/zephray/paperboy/-/blob/main/main/msg/msg.c

Copyright 2026 Wenting Zhang. The complete MIT license is preserved in
`lib/FastEPD/MSG-LICENSE`. `InkDeckVideoPulse.h` and the H752-01 `videoScan`
integration use InkDeck's existing FastEPD power control, pins and DMA transport;
they do not use the M5PaperS3 power wiring or unlicensed Paperboy application glue.

## PDF.js (PDFs in the web interface, Sticky and LILYGO)

The web interface converts uploaded PDFs with Mozilla's PDF.js 3.11.174
(`data/pdfjs`, compressed): https://github.com/mozilla/pdf.js

Copyright Mozilla Foundation. PDF.js is distributed under the Apache License
2.0. Its complete license text and source are available in the linked upstream
repository; the license notice is kept at the top of each file.

## libarchive (CBR, CB7 and CBT in the web interface, Sticky, LILYGO and Metalio)

The web interface unpacks RAR, 7z and tar comics with libarchive 3.7.7
compiled to WebAssembly (`data/libarchive`, compressed), from the npm package
libarchive-wasm 1.2.0: https://github.com/ofk/libarchive-wasm. Its source and
build script are in that repository; the files are unmodified. The RAR readers
are libarchive's own, not RARLAB's unRAR code.

libarchive (https://github.com/libarchive/libarchive):

```
Copyright (c) 2003-2018 <author(s)>
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer
   in this position and unchanged.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE AUTHOR(S) ``AS IS'' AND ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
IN NO EVENT SHALL THE AUTHOR(S) BE LIABLE FOR ANY DIRECT, INDIRECT,
INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

Parts of it are also under a 3-clause University of California license; see
`COPYING` in its source. The build script links zlib 1.3.1 (zlib license),
bzip2 1.0.8 (bzip2 license), liblzma from XZ Utils 5.6.4 (0BSD) and OpenSSL
3.4.1 (Apache License 2.0).

libarchive-wasm:

```
MIT License

Copyright (c) 2021 ofk

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

The small archives in `test/page_books` are test files from libarchive-wasm,
under the same license.

## esptool-js

The InkDeck browser installer uses Espressif's `esptool-js` Web Serial flasher:
https://github.com/espressif/esptool-js

Copyright (c) 2023 Espressif Systems (Shanghai) Co. Ltd. `esptool-js` is
distributed under the Apache License 2.0. Its complete license text and source
are available in the linked upstream repository.

## CrossPoint Reader

InkDeck's EPUB image rendering is inspired by and contains adapted concepts from
CrossPoint Reader: https://github.com/crosspoint-reader/crosspoint-reader

MIT License

Copyright (c) 2025 Dave Allie

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## bb_epaper

The InkDeck Seeed Studio Sticky display adapter uses Larry Bank's `bb_epaper` library:
https://github.com/bitbank2/bb_epaper

Copyright (c) 2024 BitBank Software, Inc. `bb_epaper` is distributed under the
GNU General Public License, version 3 or later. Its complete license text and
corresponding source are available in the linked upstream repository.

## GxEPD2

The Book32 display driver uses Jean-Marc Zingg's `GxEPD2` library:
https://github.com/ZinggJM/GxEPD2

`lib/Book32_Core/GxEPD2_750_T7_Fast.*` is a modified copy of GxEPD2 1.6.7's
`GxEPD2_750_T7` panel driver, renamed, with shorter partial-update waveform
phases and the forced-temperature fast full update from its `GxEPD2_750_GDEY075T7`
driver. `GxEPD2` is distributed under the GNU General Public License, version 3.
Its complete license text and corresponding source are available in the linked
upstream repository.

## FreeType

Reader text at sizes other than the built-in ones is drawn on the device by
FreeType 2.4.12, taken from the copy bundled in takkaO's `OpenFontRender`
library: https://github.com/takkaO/OpenFontRender

Portions of this software are copyright (c) 2013 The FreeType Project
(www.freetype.org). All rights reserved. FreeType is used under the FreeType
Project License.

## Open Sans

The reader's Open Sans fonts (`Open_Sans/`) are copyright the Open Sans Project
Authors (https://github.com/googlefonts/opensans) and are licensed under the
SIL Open Font License, version 1.1.

## minimp3 (Music app, Metalio target)

The Music app decodes MP3 files with minimp3 (`lib/Apps/AppMusic/minimp3.h`):
https://github.com/lieff/minimp3

Its authors have dedicated it to the public domain under Creative Commons
CC0 1.0 Universal: https://creativecommons.org/publicdomain/zero/1.0/

## dr_flac (Music app, Metalio target)

The Music app decodes FLAC files with David Reid's dr_flac 0.13.4
(`lib/Apps/AppMusic/dr_flac.h`, unmodified): https://github.com/mackron/dr_libs

It is offered as public domain (Unlicense) or MIT No Attribution; both texts
are at the end of that file.
