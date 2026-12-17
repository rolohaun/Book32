# InkDeck 1.5.3

Released December 17, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
update from the device.

This is a fix release for the Metalio. The other devices get the same version
number and no change in behaviour.

## Fixes on the Metalio

- **Inkade ran slow after other apps had been used.** After a song in Music,
  a Game Boy game dropped from 60 to about 46 frames a second, and stayed
  that way until the device was restarted. Games now hold full speed however
  the device was used before: Game Boy, NES and Arduboy all measured 60
  frames a second after playing music.
- **Music could freeze the device.** While a song played, the screen and the
  buttons could stop answering for several seconds at a time. Songs now play
  at the right speed and the buttons stay live.
- **"Check for updates" stopped working after a game or a song.** It answered
  "no update available" whatever the latest release was, until a restart. It
  now reaches GitHub every time.
- **A song the card could not read was treated as finished.** Music now tries
  again, and if the card still does not answer it stops and says "Could not
  read the song from the card" instead of skipping on.

What was behind the first three: part of the Metalio's internal memory is
about 30 times slower than the rest, and when the fast memory ran short the
game, the MP3 decoder or a secure connection ended up in the slow part, or
found no room at all. They now use the 16 MB of PSRAM, which is as fast as the
internal memory.

## Updating

A Metalio that has run a game or played music since it was last switched on
may answer "no update available": that is the bug this release fixes. Restart
it (switch it off and on again) and check again, or use the browser flasher.

## All four devices

Firmware and web-interface images are rebuilt as 1.5.3 for each board. Pinouts
and partition layouts are unchanged; your books, reading positions, songs and
settings are kept. Book32, Sticky and LILYGO behave as they did in 1.5.2.

InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
