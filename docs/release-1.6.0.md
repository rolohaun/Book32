# InkDeck 1.6.0

Released December 31, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
from the device's web page under Settings > Software update.

## New: FLAC in the Music app (Metalio)

- **Play FLAC files next to your MP3s.** Upload them on the web page's Music
  tab, or copy them to the MicroSD card's `/music` folder. Shuffle, repeat,
  pause and volume work the same for both.
- **From 8 kHz to 192 kHz, 16 or 24-bit**, mono, stereo or surround, with or
  without cover art.
- **A file that can't be played says so** on the screen.

The Metalio's audio chip plays 16 kHz mono, through the speaker and earbuds
alike, so a FLAC won't sound better than a good MP3. What you gain is not having
to convert your files. FLAC files are several times larger and take longer to
upload.

## All four devices

- Firmware and web-interface images are rebuilt as 1.6.0 for each board. The
  Book32, Sticky and LILYGO have no other changes. Pinouts and partition layouts
  are unchanged; your books, reading positions, games, songs and settings are
  kept.

The FLAC decoder is dr_flac (public domain / MIT-0); see THIRD_PARTY_NOTICES.md.
InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
