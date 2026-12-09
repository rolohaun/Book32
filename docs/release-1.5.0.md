# InkDeck 1.5.0

Released December 9, 2026 for Book32, Seeed Studio Sticky and LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite. Install with the matching device card in the
[browser flasher](https://rolohaun.github.io/Book32/), or update from the
device.

## New

- **Reading text at any size, 18 to 80 pixels.** Open Sans is now drawn on the
  device at exactly the size you choose, still as crisp black-and-white text.
  FreeSans keeps its three built-in sizes (18, 24 and 35 px) and uses the
  nearest. A size set in 1.4.9 or earlier carries over (Small 18 px, Medium
  24 px, Large 35 px). The web page has a size slider in place of the three
  choices, and the Settings app steps through common sizes.
- **A menu inside the book (Sticky, LILYGO).** Tap the middle of a page for
  reading settings: text size (with a preview line in the book's font), font,
  page-turn style and how often the page fully refreshes. "Library" goes back
  to the shelf; "Back to book" returns to the page. Changes are saved, and the
  book keeps your place.
- **Page-turn styles (Sticky, LILYGO).** Standard (as before), Wipe (white
  sweeps across in the direction of the turn, then the new page) and Clear
  (one white pass, then the new page). Wipe and Clear take longer per turn but
  leave less of the old page behind.
- **A new bookshelf.** Books stand on rounded 3D planks, with their titles on
  the plank's front in up to two lines. Each book has a page block, a hinge by
  its spine, rounded corners and a soft shadow. On the Book32 the selected
  book's title is shown as a white label on its plank.
- **The web page names its device** in the top bar and the browser tab.

## Fixes

- **Waking from sleep reopens your book.** Since 1.2.13, a device put to sleep
  with a book open woke to the main menu: going to sleep marked the book as
  closed. It now reopens the book at your place, on every board.

## Speed

- **The Sticky starts about twice as fast** (about 5 seconds to the menu, down
  from about 10), including when it wakes from sleep. Its slower screen used
  to wait for a clearing refresh and five boot-screen updates; it now shows
  the boot screen once, without the progress bar.

## All three devices

Firmware and web-interface images are rebuilt as 1.5.0 for each board. Pinouts
and partition layouts are unchanged. Your reading position and covers are kept;
each book's page count is recounted the first time it opens, as the text
layout has changed.

The reader uses FreeType (FreeType Project License) to draw text; see the
release's license notices. InkDeck remains AGPLv3-or-later; third-party
licenses remain in effect. The release includes complete tagged source, the
dependency source archive and license notices.
