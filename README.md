# InkDeck

InkDeck is firmware for ESP32-S3 and ESP32-S31 e-paper devices. It turns them into an
eReader with a few everyday apps, managed from a web page on your local
network.

Install it from your browser with the
**[InkDeck Browser Installer](https://rolohaun.github.io/Book32/)**.

## Supported devices

| Device | Display | Controls | Book storage |
| --- | --- | --- | --- |
| Book32 (DIY build) | 7.5 inch, 800 × 480 | Three buttons | 10 MB internal |
| Seeed Studio Sticky | 3.97 inch, 800 × 480 | Touch screen and three buttons | MicroSD, or 23 MB internal without a card |
| LILYGO T5 E-Paper S3 Pro H752-01 / Pro Lite | 4.7 inch, 960 × 540, frontlight | Touch screen and buttons | MicroSD, or internal without a card |
| Metalio E-INK4 Plus | 4.7 inch, 1216 × 684, warm/cool front light | Touch screen, three touch keys and four buttons | MicroSD, or internal without a card |

The LILYGO build supports the H752-01 / Pro Lite revision only, not the older
H752 board.

The Metalio E-INK4 Plus is sold by Pockeink:
[get one here](https://pockeink.com/?ref=ROLOHAUN) and use code
**Rolohaun10** for 10% off. Installing InkDeck replaces its stock firmware.

**Raspberry Pi:** [InkDeck for Raspberry Pi](pi/README.md) (formerly PiBook)
is a separate Python edition for a Raspberry Pi Zero 2 W with the Waveshare
7.5 inch e-Paper HAT. It is complete and installs from this repository; it is
not updated with the ESP32 releases.

## Features

- **eReader** for EPUB books, with illustrations, cover thumbnails and saved
  reading position. On the Sticky, LILYGO and Metalio it also shows **PDFs and
  manga or comics (CBZ, CBR, CB7 and CBT)**, with pinch to zoom.
- **Inkade** game player (Sticky, LILYGO and Metalio): Game Boy, Game Boy
  Color and Arduboy on all three, plus NES on the LILYGO and Metalio. On the
  Metalio, games play with a Bluetooth gamepad and have sound, through the
  speaker or Bluetooth earbuds. No games are included.
- **Music player** (Metalio): MP3 and FLAC files from the MicroSD card, played through
  the speaker or Bluetooth earbuds or a Bluetooth speaker. Upload songs on the
  web interface's Music tab.
- **Klipper monitor** for 3D printers on your network.
- **Todo list.**
- **Web interface** for uploading books and games, changing settings and
  updating the firmware.
- **Sleep screen** showing the cover of the book you are reading in grayscale,
  or a message of your choice.
- **Bluetooth LE gamepads** for menus, the eReader and Inkade.
- **Updates over Wi-Fi** from the releases on this repository.

## Installing

1. Open the [InkDeck Browser Installer](https://rolohaun.github.io/Book32/) in
   desktop Chrome or Edge.
2. Choose your device.
3. Connect it with a USB cable that carries data, and follow the steps.

Updating keeps your Wi-Fi settings, books and reading progress. The installer
never formats the MicroSD card or Book32's internal book storage. If it offers
an **Erase device** option, leave that unchecked on a device that has books on
it.

## First start

**Sticky, LILYGO and Metalio:** tap the **Wi-Fi** icon, pick your network, type its
password on the on-screen keyboard and tap **Connect**.

**Book32:** connect a phone or computer to the `InkDeck-Setup` Wi-Fi network.
If the setup page does not open on its own, browse to `192.168.4.1`. Choose your
network and enter its password.

Once connected, the device shows its IP address on the main menu. Open
`http://<that address>/` in a browser to upload books, add games and change
settings.

## Controls

**Book32**

- KEY3 moves to the next item or page; hold it to open, select or go back,
  depending on the screen.
- KEY1 moves to the previous item or page.
- KEY2 returns to the main menu from anywhere.

**Seeed Studio Sticky**

- Tap an icon or a book to open it.
- While reading, tap the left or right third of the page to turn back or
  forward.
- The up and down buttons move back and forward; the power button selects.

**LILYGO**

- Tap an icon or a book to open it. While reading, tap the left or right third
  of the page to turn back or forward.
- The BOOT button goes back. To sleep, hold it for 2 seconds and release; press
  it again to wake.
- The front and side buttons switch the frontlight on and off. Either can be
  set to Home or Back in Settings.

**Metalio E-INK4 Plus**

- Tap an icon or a book to open it. While reading, tap the left or right third
  of the page to turn back or forward.
- The round key and the two touch bars below the screen, and the side buttons,
  each do what you choose under **Settings > Buttons** (Home, Back, page
  turns, front light, volume and more). By default the volume buttons change
  the volume.
- In Inkade, play with a Bluetooth gamepad; tap outside the game to pause.
- **Settings > Bluetooth** pairs a gamepad and Bluetooth earbuds or a
  Bluetooth speaker. With earbuds connected, music and game sound go to them;
  otherwise to the speaker.
- **Music** plays the MP3 and FLAC files in the MicroSD card's `/music` folder (upload
  them on the web interface's Music tab, or copy them to the card). **Shuffle**
  and **Repeat** (all songs, or one song) are below the song's name. The volume
  buttons change the volume; taking the earbuds out pauses the song.
- **Settings > Light & Sound** has the front light, the touch sound's volume,
  the game and music volume, and the vibration strength.

**Bluetooth gamepad (all devices)**

Pair a Bluetooth LE gamepad under **Settings** on the device or in the web
interface. Put the gamepad in its BLE pairing mode first. Gamepads that only
use Classic Bluetooth cannot connect: the ESP32-S3 does not support it, and
InkDeck uses only Bluetooth LE on the Metalio's ESP32-S31. The 8BitDo Ultimate 2C Wireless works in its Bluetooth mode.

**PDFs and manga (Sticky, LILYGO and Metalio)**

Upload a PDF, or a comic as a CBZ, CBR, CB7 or CBT (or a plain ZIP, RAR or 7z of
page images), in the web interface. Your browser
turns it into pages sized for the device before uploading, so any PDF works,
including scanned ones, and so do pages in WebP or progressive JPEG. Converting
needs no internet; only PDFs with non-embedded Asian fonts fetch extra
character data. A CBZ copied straight to the MicroSD card also opens if its
pages are plain JPEG or PNG; the other formats have to be uploaded. Password
protected archives, and RARs made as "solid" archives by WinRAR 4 or older,
can't be opened.

- Pinch to zoom (up to 4x), drag to move around a zoomed page, swipe to turn
  the page.
- Tap the middle to zoom in on that spot, and again to zoom back out.
- Zoomed in, tapping the right side (or the next button) moves one screen
  along the page in reading order, then down a row, then on to the next page.
- **Manga page order** turns pages right to left. It is in the web
  interface's reader settings and on the device under Settings > Reading
  display. On the LILYGO, pages show in 16 grays (**Grayscale pages**),
  and **Zoomed view** chooses between Fast (black and white, no flash) and
  Grayscale (16 grays, a full refresh per step) for zoomed pages.

## Games (Inkade)

Upload `.gb`, `.gbc` and Arduboy `.hex` games (and `.nes` on the LILYGO and
Metalio) from the web
interface, or copy them to the `/roms` folder on the MicroSD card. Games need a
MicroSD card. They save automatically when you leave them, and you can also use
save slots.

To change which gamepad button does what, tap **Controls** in the Inkade
library, tap an action, then press the button you want. Each action has one
button; picking a button already in use swaps the two. Select + Start together
always opens the pause menu.

On the Sticky, Inkade's fast video is a port of
[InkBoy](https://github.com/kuslota/InkBoy) by kuslota, with its settings and
presets; see [Inkade on the Sticky](docs/inkade-sticky.md). E-paper games can
leave faint ghost images; tap the game screen to clean them up.

## Building a Book32

Book32 is a Seeed Studio XIAO ESP32-S3 (16 MB flash, 8 MB PSRAM) connected to
a 7.5-inch 800 × 480 e-paper panel (GD7965 controller).

| E-paper pin | Function | XIAO ESP32-S3 pin |
| --- | --- | --- |
| VCC | 3.3 V | 3V3 |
| GND | Ground | GND |
| DIN | MOSI | GPIO 9 |
| CLK | SCK | GPIO 7 |
| CS | Chip select | GPIO 44 |
| DC | Data/command | GPIO 10 |
| RST | Reset | GPIO 38 |
| BUSY | Busy | GPIO 4 |

- **Buttons** (to GND): KEY3 (next, hold to select) on GPIO 5, KEY1
  (previous page) on GPIO 2, KEY2 (main menu) on GPIO 3.
- **Battery sense:** voltage on GPIO 1; the measurement switch on GPIO 6
  (active high).

## Releases

Every release, with notes and firmware files, is on the
[releases page](https://github.com/rolohaun/Book32/releases). Devices update
from the latest release when you start an update from the web interface or the
device menu.

## License

InkDeck is licensed under the GNU Affero General Public License, version 3 or
later; see [LICENSE.md](LICENSE.md) and [COPYING](COPYING). It includes
third-party code under its own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Each release includes the
complete source code and license notices.
