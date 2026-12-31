# InkDeck 1.5.7

Released December 31, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
from the device's web page under Settings > Software update.

This release is about ghosting in Inkade on the Seeed Studio Sticky.

## Sticky: Inkade

- **Tap the game screen to refresh works again.** Since 1.4.0 the tap did
  nothing. It now holds the game for about two seconds, cleans the whole screen
  with one full refresh, and carries on where you were.
- **Panel information.** The bottom of Inkade > Display shows what the display
  controller says about itself: the driver, factory waveform version, VCOM,
  mode bytes, panel ID and its temperature when the device started, with the
  InkDeck version.
- **A shorter Display page.** The transition test and the grayscale tuning
  (doses, hold flags, history, pair hold mode, scans per frame, retarget dose)
  are gone from the menu. Screen, Mode, Show FPS, Preset, Restore default and
  the pulses of the dithered mode stay. Presets still carry the tuning.

### If games leave ghosts on your Sticky

Please send a photo of the Inkade > Display page and one of the ghosting, and
say how long you had been playing. Some Stickys show much more ghosting than
others, and this helps to find out why.

Stickys sold from about November 2026 can have a newer display controller, the
SSD2677. InkDeck does not support it yet: expect the screen to stay as it was
after installing.

## All four devices

- Firmware and web-interface images are rebuilt as 1.5.7 for each board. The
  Book32, LILYGO and Metalio have no other changes. Pinouts and partition
  layouts are unchanged; your books, reading positions, games, songs and
  settings are kept.

InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
