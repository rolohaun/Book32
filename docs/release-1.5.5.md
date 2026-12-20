# InkDeck 1.5.5

Released December 20, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
from the device's web page under Settings > Software update.

## Inkade: play in landscape on the Sticky and LILYGO

Games can now be turned sideways for a gamepad that is held in landscape, as
the Metalio could already do. The menus stay portrait; only the game turns.

- **Sticky:** Inkade's **Display** page (top right of the game list) has a new
  **Screen** row. Tap it to choose Portrait, Landscape or Landscape, flipped.
- **LILYGO:** the pause screen's bottom row now has a **Screen** button beside
  **Restart game**, as the Metalio's pause screen has. It switches between
  Portrait, Landscape and Flipped.
- The choice applies from the next resume and is remembered.
- In landscape the game sits centered on the screen at the same size as in
  portrait (Game Boy 2x on the Sticky, 3x on the LILYGO; NES 2x on the
  LILYGO). There are no on-screen buttons: play with a Bluetooth gamepad or
  keyboard. The gamepad's Home button pauses, and so does a tap outside the
  game. On the Sticky the side keys still work as A and B.

## Metalio: snappier screen and reader fixes

- **One flash, not two.** A full refresh flashed the screen twice. It now
  flashes once and takes about 1 second instead of 1.7.
- **Fewer full refreshes.** Opening a screen (Settings and its pages, menus,
  the library) no longer flashes. The screen is cleaned with one full refresh
  after 15 refreshes, as the Metalio's own firmware does. The device still
  gives a full refresh when it starts, when a book opens, after a game, and at
  the eReader's "full refresh every N pages" setting.
- **Pictures in books could show as a crossed box**, more often just after
  starting. Reading the picture from the SD card failed when the device was
  short of a kind of internal memory. Book reads no longer need it.
- **The Flip page turn could stop flipping** and turn pages plainly. With a
  book open, internal memory ran out; a book now keeps its layout in PSRAM, and
  the flip plays on every turn.

## All four devices

Firmware and web-interface images are rebuilt as 1.5.5 for each board. Pinouts
and partition layouts are unchanged; your books, reading positions, songs and
settings are kept.

InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
