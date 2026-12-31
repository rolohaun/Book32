# InkDeck 1.5.8

Released December 31, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
from the device's web page under Settings > Software update.

This release fixes the heavy ghosting some Seeed Studio Stickys had in Inkade.

## Sticky: Inkade

- **Games no longer turn the screen gray on affected Stickys.** Every panel
  stores its own reference voltage (VCOM). On an affected Sticky it is -3.5 V,
  which is too negative for the fast pulses games use: the whole screen went
  gray and old menus showed through. Games now use at most -2.5 V, which cleared
  it on that Sticky. A panel that is already at -2.5 V or less negative keeps
  its own value, and menus and books always do.
- **Game VCOM setting.** Inkade > Display has a new Game VCOM row. Leave it on
  Auto unless games still leave ghosts; the - and + buttons change it in 0.1 V
  steps. It applies the next time a game starts, and Restore default sets it
  back to Auto. Nothing is written permanently to the panel.

If your Sticky still ghosts in games on Auto, please send a photo of the
Inkade > Display page, and say which Game VCOM value looks best.

## All four devices

- Firmware and web-interface images are rebuilt as 1.5.8 for each board. The
  Book32, LILYGO and Metalio have no other changes. Pinouts and partition
  layouts are unchanged; your books, reading positions, games, songs and
  settings are kept.

InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
