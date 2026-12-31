// presentation_gate.h — passive detector for WPS / PowerPoint startup and loading.
//
// WPS registers a presentation in the Running Object Table (ROT) before the
// deck has finished loading in some builds (reported with WPS 12.1.0.29690
// 32-bit). Calling automation properties on that half-loaded object makes WPS
// sit forever on its loading screen. Nothing in this file calls COM: it only
// looks at top-level window titles/classes and process ages, so the poller can
// stay away from WPS while it is opening a document.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <string>
#include <unordered_map>
#include <vector>

enum class GateState {
    Ready,           // safe to use automation
    WpsBusy,         // WPS is starting up or opening/loading a presentation
    PowerPointBusy,  // PowerPoint splash screen is up
    Settling,        // state just changed; waiting for it to stay quiet
};

class PresentationGate {
public:
    // Samples windows/processes. Call it from the UI thread every poll tick
    // (cheap: one process snapshot + EnumWindows, no COM). The returned state is
    // Ready only after WPS/PowerPoint has been quiet for kQuietMs.
    GateState Sample(ULONGLONG now);

    bool Allows() const { return allowed_; }

    // Short human-readable reason for the last non-Ready state (for the log).
    const std::wstring& Detail() const { return detail_; }

    // Lower-cased file names of the documents named by visible WPS presentation
    // windows, filled on every Sample(). Available even while the gate is busy
    // (loading) or while automation is blocked, so the app can still recognise
    // which deck is being opened and offer the reminder early.
    const std::vector<std::wstring>& DocTitles() const { return docTitles_; }

    static ULONGLONG QuietMs() { return kQuietMs; }

private:
    static constexpr ULONGLONG kQuietMs = 900;       // quiet period before touching COM
    static constexpr ULONGLONG kStartupMs = 20000;   // fresh wpp.exe without a window yet

    ULONGLONG blockUntil_ = 0;
    bool allowed_ = true;
    std::wstring detail_;
    std::unordered_map<HWND, std::wstring> nonReady_;
    std::vector<std::wstring> docTitles_;
    bool initialized_ = false;
};
