# InkDeck 1.5.0

Released December 9, 2026 for Book32, Seeed Studio Sticky and LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite. Install with the matching device card in the
[browser flasher](https://rolohaun.github.io/Book32/), or update from the
device.

## New device: Metalio E-INK4 Plus (experimental)

InkDeck now installs on the Pockeink **Metalio E-INK4 Plus** (ESP32-S31, 4.7
inch, 1216 × 684, warm/cool front light) from its own card in the
[browser flasher](https://rolohaun.github.io/Book32/). It has the eReader,
Todo, Klipper, Settings and Inkade (Game Boy, Game Boy Color, NES and Arduboy),
played with a Bluetooth LE gamepad, with sound through the speaker or through
Bluetooth earbuds paired under Settings > Light & Sound > Bluetooth audio. The
touch keys and side buttons are set under Settings > Buttons; the volume
buttons change the volume. Installing replaces the stock firmware. Known
issue: after a long game, the screen can show a faint dark ghost until the
next refreshes.

Get one from [Pockeink](https://pockeink.com/?ref=ROLOHAUN) with code
**Rolohaun10** for 10% off.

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

## Updated December 10, 2026

The 1.5.0 images were rebuilt with these changes; installing 1.5.0 again
picks them up.

- **One header on every app screen.** Each app's main screen (eReader
  bookshelf, Todo, Klipper, Settings, Inkade) has a **Home** button with a
  house icon in the top-left corner that goes to the home screen. Screens
  inside an app (Settings pages, reading settings, Inkade's controls, display
  and saves screens) have a **Back** button in the same place. The labels
  "< Menu", "< InkDeck", "< Inkade" and "Back to Menu" are gone.
- **Klipper responds to touch:** tap Home, or tap anywhere else to scan or
  refresh.
- **Metalio E-INK4 Plus (built from source):** sleep-screen covers use a gray
  scale measured on this panel instead of the LILYGO's, so they are no longer
  too dark; after a long Inkade session the screen gets a second cleaning
  refresh a minute after leaving the game, which clears the gray bleed; larger
  book covers on the bookshelf.
- Serial test commands: `sleep off` / `sleep on` (until restart),
  `gray pulses` and `gray levels` for tuning grayscale, and `key` presses
  count as activity.

## All three devices

Firmware and web-interface images are rebuilt as 1.5.0 for each board. Pinouts
and partition layouts are unchanged. Your reading position and covers are kept;
each book's page count is recounted the first time it opens, as the text
layout has changed.

The reader uses FreeType (FreeType Project License) to draw text; see the
release's license notices. InkDeck remains AGPLv3-or-later; third-party
licenses remain in effect. The release includes complete tagged source, the
dependency source archive and license notices.
