# InkDeck 1.5.6

Released December 30, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
from the device's web page under Settings > Software update.

This release makes InkDeck faster, most of all on the Book32.

## Faster reading

Measured on one Book32 and one Sticky, opening the same book before and after
the update:

| | 1.5.5 | 1.5.6 |
|---|---|---|
| Book32: open a book | 7.1 s | 2.7 s |
| Book32: turn on to finished shelf | 9.1 s | 6.5 s |
| Book32: gray covers on the shelf | 2.8 s | 2.05 s |
| Book32: turn a page | 1.15 s | 1.06 s |
| Sticky: open a book | 7.1 s | 5.9 s |

- **Opening a book** does less work: chapters are matched to the table of
  contents in one pass, and the loading screen is drawn only when opening takes
  long enough to need it.
- **Pictures in books** are scaled faster, with the same result.
- **Your place in a book** is saved once you stop turning pages for 5 seconds
  (it was 2), so saving gets in the way of page turns less often. It is still
  saved when you leave the book.
- The LILYGO and Metalio share the reader changes. Their times were not
  measured.

## Book32: shelf and screen

- Data goes to the screen in larger pieces, and gray covers send only the part
  of the screen they fill. The tones are unchanged.

## All four devices

- An available update is remembered, so its card shows as soon as the home
  screen is drawn after a restart.
- The processor rests between checks while the device is idle, on every board.
- Firmware and web-interface images are rebuilt as 1.5.6 for each board.
  Pinouts and partition layouts are unchanged; your books, reading positions,
  songs and settings are kept.

InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
