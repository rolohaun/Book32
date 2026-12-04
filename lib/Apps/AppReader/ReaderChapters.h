#pragma once
#include <Arduino.h>

class EpubLoader;

// Chapter jumps from the web page. `filename` is a book as /api/books lists it
// (a name in the root of the ebook storage); only EPUBs have chapters.
//
// The reader saves each book's chapter list to /.chapters when it opens the
// book, so the web page can show it at once. A book never opened on the device
// has no saved list: buildList() opens it once and saves one.
namespace ReaderChapters {

// Saves the chapter list of the book the reader just opened (main loop).
// Skipped when the saved list is already for this copy of the book.
void remember(const String& path, uint32_t fingerprint, EpubLoader& loader);

// The saved list as the web page's JSON, with the chapter the book is saved
// at: {"status":"ok","title":...,"current":<section or -1>,"chapters":[{"index":n,"title":...}]}.
// False when there is no saved list for this copy. Quick (small file reads),
// so the web server's task may call it.
bool savedList(const String& filename, String& json);

// Opens the book, saves its list and writes the JSON (or an error as
// {"status":"error","message":...}). Takes seconds on a big book: main loop only.
bool buildList(const String& filename, String& json);

// Saves the start of reading-order section `chapter` as the book's position
// and makes it the book to continue. Needs the saved list (to check `chapter`).
bool savePosition(const String& filename, int chapter);

// Deletes a book's saved list (when the book is deleted).
void forget(const String& filename);

}  // namespace ReaderChapters
