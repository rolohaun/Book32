# InkDeck 1.5.2

Released December 16, 2026 for Book32, Seeed Studio Sticky, LILYGO T5 E-Paper
S3 Pro H752-01 / Pro Lite and Metalio E-INK4 Plus. Install with the matching
device card in the [browser flasher](https://rolohaun.github.io/Book32/), or
update from the device.

## Touch screens: a press you can see (Sticky, LILYGO, Metalio)

- **Buttons darken when you tap them.** Every button, list row, app icon and
  book on the touch devices turns black for a moment as soon as it is tapped,
  before the screen changes: in Settings, the app menu, the bookshelf, the
  reading menu, Inkade's menus, Todo and Music. Page turns stay as they were.
- **Choose from a list.** Sleep timeout, the sleep screen and the reading size
  in Settings now open a list of the choices, with the current one marked,
  instead of stepping to the next value on each tap. On the LILYGO the same
  goes for the brightness and the two button actions.

## New on the Metalio

- **Music.** A new app plays the MP3 files in the MicroSD card's `/music`
  folder through the speaker or Bluetooth earbuds. Upload songs on the web
  page's new Music tab. Shuffle and Repeat (all songs, or one song) are on
  the screen, and are remembered. The volume buttons change the volume, and
  the song pauses when the earbuds are taken out or switched off. The sound is 16 kHz
  mono, which is what the Metalio's audio chip carries.
- **Music is an app you choose**, like Todo, Klipper and Inkade: tick it in
  the browser flasher, or later on the web page under Settings > Apps.
- **Bluetooth has its own page in Settings**, right under Wi-Fi: pair a
  gamepad, and earbuds or a Bluetooth speaker, in one place. (The gamepad was
  under Buttons, the earbuds under Light & Sound.)
- **Two volumes.** Settings > Light & Sound and the web page now have a touch
  sound volume and a game and music volume. The volume buttons change the game
  and music volume. Your volume from before carries over to both.

## Fixes

- **Metalio: earbuds paired but stayed silent.** After a search for earbuds
  the audio chip stopped sending sound to them, and a song's time stood still.
  Sound now starts as soon as the earbuds connect.
- **Metalio: "Bluetooth audio unavailable".** The audio chip sometimes ignored
  the switch to Bluetooth; it is now given time and asked again.
- **Metalio: the first touch after a pause made no sound.** The speaker's
  amplifier needs a moment after it is switched on, and the click was over
  before it was ready. The amplifier now wakes as your finger lands, and the
  click waits for it.
- **Metalio: earbuds switched off are noticed**, and sound returns to the
  speaker.
- **Metalio: an audio chip that stops answering recovers by itself** at the
  next start (a three second buzz, then one restart).
- **Touch sound and vibration come at the moment of the tap** on every button,
  rather than after the screen has started to change, and no longer differ
  from one button to the next.

## Browser flasher

- The Metalio's apps now include Music.

## All four devices

Firmware and web-interface images are rebuilt as 1.5.2 for each board. Pinouts
and partition layouts are unchanged; your books, reading positions and
settings are kept. Book32 has no touch screen and is otherwise unchanged.

A Metalio that had its apps chosen in the flasher or on the web page gets
Music by ticking it under Settings > Apps on the web page. A Metalio that
never chose (it shows every app) has Music after the update.

InkDeck remains AGPLv3-or-later; third-party licenses remain in effect. The
release includes complete tagged source, the dependency source archive and
license notices.
