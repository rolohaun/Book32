# InkDeck 1.5.4

Released December 17, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
from the device's web page under Settings > Software update.

## Updating from the device

- **Every device shows an update card.** When a newer InkDeck is out, the main
  menu gets an **Update** tile after the apps, on the Sticky, LILYGO and
  Metalio as well as the Book32. Tap it (Book32: select it) and the device
  downloads and installs the update, then restarts. A Metalio with all six
  apps has no free place for a tile and shows an update bar under the tiles
  instead.
- **An Update book on the bookshelf**, when the bookshelf is the home screen
  (a device with only the eReader app). Touch devices show it next to the
  Settings book.
- **The update installs everything.** Updating from the device now installs
  the web page's files along with the firmware, as the web page's update
  button does. Before, it installed the firmware only.

## Fixes

- **Book32: Update restarted the device and installed nothing.** Selecting
  Update on the Book32 itself crashed as the download began. It now runs the
  same way as the web page's update.
- **Faster downloads.** The device keeps its processor at full speed during
  an update: the firmware download takes about 40 seconds instead of a minute.

## Getting 1.5.4 onto a Book32

The crash is in the firmware that does the updating, so a Book32 on 1.5.3 or
older cannot install this from its own Update tile. Update it once from its
web page (Settings > Software update) or with the browser flasher. From 1.5.4
on, the tile works.

## All four devices

Firmware and web-interface images are rebuilt as 1.5.4 for each board. Pinouts
and partition layouts are unchanged; your books, reading positions, songs and
settings are kept.

InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
