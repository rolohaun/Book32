# InkDeck 1.5.1

Released December 13, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
update from the device.

## Metalio E-INK4 Plus is now a supported device

The Pockeink **Metalio E-INK4 Plus** is no longer experimental: it is a fully
supported InkDeck device, with its own card in the browser flasher and updates
from the device like the other boards.

Get one from [Pockeink](https://pockeink.com/?ref=ROLOHAUN) with code
**Rolohaun10** for 10% off.

## New on the Metalio

- **Boot animation.** An ink drop falls and splashes, the open-book logo and
  the InkDeck wordmark appear out of it, and a slim bar follows startup. The
  ESP32-S31's 2D graphics hardware draws it while startup carries on, and the
  device reaches the menu about 0.7 s sooner than with the old boot screen.
- **"Flip" page turn.** A fourth page-turn style next to Standard, Wipe and
  Clear: the page swings about the spine as it turns. Choose it in the reader's
  menu (tap the middle of a page) or on the web page's reading settings. Full
  refreshes stay plain.
- **Vibration strength.** "Vibrate on touch" is now Off, Light, Medium or
  Strong, under Settings > Light & Sound and on the web page. Vibration that
  was on before carries over as Medium, the same buzz as before.
- **Inkade in landscape.** The pause screen has Screen: Portrait, Landscape or
  Landscape, flipped, for playing with the gamepad held sideways.
- **Inkade at 30 frames a second** for Game Boy, Game Boy Color and NES: the
  screen is now updated through a faster path (28 ms a frame instead of 37).
- **Pictures in books open much faster.** JPEG pictures and covers are decoded
  by the ESP32-S31's JPEG hardware: about 20 ms instead of about 0.7 s. Pictures
  it can't handle still open the usual way.

## Fixes

- **Metalio: motor or speaker amplifier stuck on.** The touch task and the main
  loop could read the shared I2C bus at the same time and get each other's
  bytes; a wrong byte written back could leave the vibration motor or the
  amplifier running. Every bus transaction now waits its turn, the board's
  outputs are kept from a saved copy rather than read back, and a failed
  "off" is retried.
- **A gamepad that is switched off no longer interrupts Wi-Fi.** InkDeck used
  to listen for a saved pad at full power for up to 4 seconds on each
  reconnect attempt. It now first takes a short, low-power look and only tries
  to connect when the pad is there (with a full attempt every few minutes in
  case the look misses it). After a minute without the pad, it tries every 15
  seconds instead of every 4.
- **Inkade: still scenes cost less.** Parts of the picture that have settled
  are skipped when the screen is updated.

## Browser flasher

- The Metalio card installs as a supported device.
- The Metalio restarts by itself after flashing.

## All four devices

Firmware and web-interface images are rebuilt as 1.5.1 for each board. Pinouts
and partition layouts are unchanged; your books, reading positions and
settings are kept.

InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
