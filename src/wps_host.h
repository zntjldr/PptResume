// wps_host.h — talks to WPS Presentation / PowerPoint through COM late binding.
//
// Open presentations are discovered through the Running Object Table (file
// monikers) and, as a fallback, through the presentation application's own
// Presentations collection: some WPS builds never register a document under
// its path in the ROT when its load was interrupted by a WPS modal dialog
// (e.g. "missing fonts"), yet the deck is still listed by the application
// object. We never cache COM pointers across scans, so the tool can never keep
// an Office process alive.
#pragma once

#include <string>
#include <vector>

namespace host {

struct LiveDoc {
    std::wstring path;      // Presentation.FullName
    int page = 0;           // current page (1-based), 0 when unknown
    bool pageKnown = false;
    int total = 0;          // Slide count, 0 when unknown
    bool presenting = false;  // true while a slide show window is active
    // True when the document was only inferred from its WPS window title plus
    // the ROT moniker name because automation was unavailable (deck still
    // loading or blocked by a WPS dialog). Presence-only: it never overrides a
    // real page reading.
    bool synthetic = false;
};

struct ScanResult {
    std::vector<LiveDoc> docs;
    int rotEntries = 0;
    // Number of presentations that the application reports through its
    // Presentations collection but whose path could not be read this round
    // (e.g. WPS is blocked by a modal dialog). A non-zero value means the scan
    // is incomplete and must not be used to decide that a document was closed.
    int incomplete = 0;
};

// Reads the state of every currently open presentation. Never throws, never
// keeps references. Returns an empty list when no presentation app is running.
ScanResult ScanOpenDocuments();

// Cheap, passive helper: lists the display names of document-style monikers in
// the Running Object Table (e.g. "K:\...\deck.pptx"). Only IMoniker::GetDisplayName
// is used, which never calls into WPS / PowerPoint, so it is safe while the
// presentation app is busy loading or blocked by a dialog. Used to attach a
// full path to a document that was recognised from its WPS window title.
std::vector<std::wstring> EnumRotDocumentPaths();

// Passive helper: full paths of presentation files that WPS / PowerPoint
// processes currently hold open, recovered from the processes' open file
// handles. No COM call is made into the application, so it also works while a
// deck is still loading or the application is blocked by one of its own modal
// dialogs (before the ROT holds a path moniker for the document).
std::vector<std::wstring> EnumOpenPresentationFilePaths();

enum class JumpStatus { Ok, NotFound, Failed, BadPage };

// Jumps to `page` in the open presentation matching `path`.
// Works in both edit view (View.GotoSlide) and slide show
// (SlideShowWindow.View.GotoSlide). When `activate` is true the document
// window is also brought to the front (used for an explicit user choice);
// pass false for automatic actions so another application (classroom software,
// a document being edited, ...) never loses the foreground.
JumpStatus JumpToPage(const std::wstring& path, int page, bool activate = true);

}  // namespace host
