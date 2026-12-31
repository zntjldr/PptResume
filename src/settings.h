// settings.h — user preferences stored in %APPDATA%\PptResume\settings.json.
#pragma once

#include <string>

// How the touch-optimised layout is chosen.
enum TouchMode {
    kTouchAuto = 0,  // use the large touch layout when a touch screen is present
    kTouchOn = 1,    // always use the large touch layout
    kTouchOff = 2,   // always use the compact desktop layout
};

struct Settings {
    int touchMode = kTouchAuto;
    int timeoutSeconds = 20;  // 0 = never auto-skip; otherwise 5..120
    bool sound = true;        // play a short chime when a resume prompt appears

    // Missing file -> defaults (returns true). Clamps out-of-range values.
    bool Load();
    bool Save() const;

    static std::wstring FilePath();
};

// True when Windows reports a digitizer with touch support.
bool HasTouchScreen();

// Decides between the touch layout and the compact desktop layout.
bool UseTouchLayout(const Settings& s);
