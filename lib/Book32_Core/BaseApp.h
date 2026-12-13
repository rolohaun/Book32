#pragma once
#include <Arduino.h>

class App {
public:
    virtual ~App() {}
    
    // Called when the app is first loaded/switched to
    virtual void start() {}
    
    // Called every loop iteration
    virtual void update() {}
    
    // Called when screen updates needed
    virtual void draw() {}
    
    // Called when app is being switched away from
    virtual void stop() {}

    // Called instead of stop() when the device goes to sleep. Waking is a
    // restart, so an app can keep what it needs to come back to (the reader
    // keeps the open book marked to reopen).
    virtual void stopForSleep() { stop(); }

    // Called when the display changed underneath the app (e.g. rotation flip)
    // and the current screen must be fully repainted without losing state.
    virtual void forceRedraw() {}

    // Apply a new reading font size (pixels). Only the reader acts on this;
    // other apps ignore it. Lets the web layer drive it through the App*
    // interface without depending on reader internals.
    virtual void applyFontSize(int px) {}

    // Apply the reader font family. Only the reader acts on this hook.
    virtual void applyFontFamily(bool useOpenSans) {}

    // Apply the reader's page-turn style (ReaderFontSize::PageTurn). Only the reader acts on it.
    virtual void applyPageTurn(uint8_t style) {}

    // False while the app needs the full CPU clock and a fast main loop even
    // without input (a game playing). Idle apps drop to 80 MHz (touch boards).
    virtual bool allowsIdleCpu() { return true; }

    // Metadata
    virtual const char* getName() = 0;
    // Returns font icon char (if using font) or empty
    virtual const char* getIcon() { return ""; } 
    // Returns bitmap icon (if using bitmap) or nullptr
    virtual const uint8_t* getIconImage() { return nullptr; }
};
