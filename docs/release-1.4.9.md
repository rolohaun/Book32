# InkDeck 1.4.9

Released December 4, 2026 for Book32, Seeed Studio Sticky and LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite. Install with the matching device card in the
[browser flasher](https://rolohaun.github.io/Book32/), or update from the
device.

## New

- **Arduboy games from `.hex` files (Sticky, LILYGO).** Upload an Arduboy game's
  `.hex` file on the web page's Game ROMs tab, or copy it to `/roms` on the
  MicroSD card, and it appears in Inkade's Arduboy tab. Inkade now emulates the
  Arduboy's processor (ATmega32U4), screen, buttons, saves and beeper. Each
  game's progress is kept next to its file. Light games run at full speed;
  the heaviest (3D games, for example) run somewhat slower than on an Arduboy.
  Games that need the Arduboy FX flash chip, and `.arduboy` package files, are
  not supported.
- **Ink Claim (Sticky, LILYGO).** A second built-in Arduboy game, written for
  InkDeck: walk a trail across the open paper to fence off land, without
  letting a drifter touch the trail, and claim 75% to clear each level.
- **Jump to a chapter from the web page.** Each EPUB under "Your books" has a
  Chapters button. Pick a chapter and the book opens there the next time you
  read it. InkDeck saves a book's chapter list when it opens the book, so the
  list appears at once.
- **A blank sleep screen.** Leave the sleep message empty and the screen is
  left blank when the device sleeps (with "Sleep message only" selected).

## Battery and speed

- **Inkade on the LILYGO shows 30 frames a second by default.** Games still run
  at full speed; the emulator skips drawing the frames the screen does not
  show, which cuts its work by about a third and the panel's by about half. The
  pause screen has a 30 fps / 60 fps button beside Resume.
- **Inkade on the Sticky** also skips drawing frames the panel will not show,
  sends the panel only the rows that changed, and rests while the panel is
  busy instead of spinning.
- **Idle power on the Sticky and LILYGO.** Every app, not only the reader, now
  slows the processor to 80 MHz after 1.5 seconds without input (never while a
  game is playing), and the main loop rests between passes.

## Fixes

- **Book32 sleep message.** The Book32 has no power button, so its default
  message is now "Press button to wake". A Book32 still showing the old
  default is updated; custom messages are kept.

## All three devices

Firmware and web-interface images are rebuilt as 1.4.9 for each board. Pinouts
and partition layouts are unchanged.

InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
