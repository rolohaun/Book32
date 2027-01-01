# InkDeck 1.5.9

Released December 31, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
from the device's web page under Settings > Software update.

## New: CBR, CB7 and CBT comics (Sticky, LILYGO and Metalio)

- **Upload comics in every common format.** The web page's Upload a book now
  takes CBR, CB7 and CBT as well as CBZ, and plain RAR and 7z files of page
  images as well as ZIP. As with PDFs, your browser unpacks the file and sizes
  the pages for the device before uploading. This needs no internet.
- **The wrong extension doesn't matter.** Many .cbr files are really ZIPs; the
  file's contents decide how it is opened.
- **Older archives with unreadable page names** (Japanese ones, for example)
  open too, with the pages in the archive's own order.
- **Damaged files are reported** instead of becoming a book with missing pages.

Password protected archives can't be opened, nor can "solid" archives made by
WinRAR 4 or older. For those, extract the pages and upload them as a ZIP. These
formats have to be uploaded from the web page; only a CBZ can be copied straight
to the MicroSD card.

## All four devices

- Firmware and web-interface images are rebuilt as 1.5.9 for each board. The
  Book32 has no other changes. Pinouts and partition layouts are unchanged; your
  books, reading positions, games, songs and settings are kept.

The archive reader is libarchive (BSD license); see THIRD_PARTY_NOTICES.md.
InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
