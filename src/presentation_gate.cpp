// presentation_gate.cpp
#include "presentation_gate.h"

#include <tlhelp32.h>

#include <algorithm>
#include <vector>

#include "util.h"

namespace {

constexpr wchar_t kWpsFrameClass[] = L"PP12FrameClass";
constexpr wchar_t kWpsProcess[] = L"wpp.exe";
constexpr wchar_t kPptProcess[] = L"POWERPNT.EXE";
// A freshly started wpp.exe may already hold a ROT entry before its window is
// visible; treat it as busy for this long.
constexpr ULONGLONG kStartupMs = 20000;

struct ProcEntry {
    DWORD pid = 0;
    bool young = false;  // started less than kStartupMs ago
};

ULONGLONG FileTimeToU64(const FILETIME& ft) {
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return u.QuadPart;
}

std::vector<ProcEntry> FindProcesses(const wchar_t* exeName) {
    std::vector<ProcEntry> out;
    const std::wstring want = ToLowerInvariant(exeName);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    FILETIME nowFt;
    GetSystemTimeAsFileTime(&nowFt);
    const ULONGLONG now100 = FileTimeToU64(nowFt);
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (ToLowerInvariant(pe.szExeFile) != want) continue;
            ProcEntry e;
            e.pid = pe.th32ProcessID;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.pid);
            if (h) {
                FILETIME creation{}, exitT{}, kernel{}, user{};
                if (GetProcessTimes(h, &creation, &exitT, &kernel, &user)) {
                    const ULONGLONG c = FileTimeToU64(creation);
                    if (now100 > c) e.young = (now100 - c) / 10000ULL < kStartupMs;
                }
                CloseHandle(h);
            }
            out.push_back(e);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return out;
}

std::wstring Trim(std::wstring s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}

// Strips a trailing slide marker " - [ 3 ]" (digits only) from a document name.
// Returns true when a marker was present. Requiring digits keeps names that
// themselves contain " - [" (e.g. "a - [1].pptx") from being truncated.
bool StripSlideMarker(std::wstring& name) {
    std::wstring s = Trim(name);
    if (s.size() < 6 || s.back() != L']') return false;
    const size_t lb = s.rfind(L" - [");
    if (lb == std::wstring::npos || lb == 0) return false;
    const std::wstring inner = Trim(s.substr(lb + 4, s.size() - (lb + 4) - 1));
    if (inner.empty()) return false;
    for (const wchar_t c : inner) {
        if (c < L'0' || c > L'9') return false;
    }
    name = Trim(s.substr(0, lb));
    return !name.empty();
}

// Index of the " - " that introduces the WPS application suffix ("WPS 演示",
// "WPS Presentation", "WPS"), or npos when the title has no such suffix.
// Searching from the right keeps file names that themselves contain " - "
// intact ("a - b.pptx - WPS 演示" -> prefix "a - b.pptx"), and requiring the
// right-hand part to start with "WPS" avoids splitting inside the file name.
size_t WpsSuffixSep(const std::wstring& title) {
    size_t pos = title.rfind(L" - ");
    while (pos != std::wstring::npos) {
        const std::wstring right = ToLowerInvariant(Trim(title.substr(pos + 3)));
        if (right.rfind(L"wps", 0) == 0) return pos;
        if (pos == 0) break;
        pos = title.rfind(L" - ", pos - 1);
    }
    return std::wstring::npos;
}

// Loaded WPS edit window: "课件.pptx - [ 1 ] - WPS 演示" (slide marker present
// right before the application suffix). A loading window only has the form
// "课件.pptx - WPS 演示", even when the file name itself contains " - [".
bool IsReadyWpsTitle(const std::wstring& title) {
    const size_t sep = WpsSuffixSep(title);
    std::wstring prefix = (sep == std::wstring::npos) ? Trim(title) : Trim(title.substr(0, sep));
    return StripSlideMarker(prefix);
}

// WPS window title that names a document, e.g. "课件.pptx - WPS 演示" or
// "a - b.pptx - [ 3 ] - WPS 演示". While loading the slide marker is missing;
// in slide show mode it is also missing, which is disambiguated by the
// separate Slide Show window.
bool IsWpsDocTitle(const std::wstring& title, std::wstring* prefixOut) {
    const size_t sep = WpsSuffixSep(title);
    if (sep == std::wstring::npos || sep == 0) return false;
    std::wstring prefix = Trim(title.substr(0, sep));
    StripSlideMarker(prefix);
    while (!prefix.empty() && prefix[0] == L'*') prefix.erase(prefix.begin());
    if (prefix.empty()) return false;
    if (prefixOut) *prefixOut = ToLowerInvariant(prefix);
    return true;
}

// Lower-cased document file name carried by a WPS frame title, either the ready
// form "deck.pptx - [ 3 ] - WPS 演示" or the loading form "deck.pptx - WPS 演示".
std::wstring DocNameFromTitle(const std::wstring& title) {
    std::wstring prefix;
    if (!IsWpsDocTitle(title, &prefix)) return L"";
    return prefix;
}

bool IsSlideShowTitle(const std::wstring& lowerTitle) {
    return lowerTitle.find(L"slide show") != std::wstring::npos || lowerTitle.find(L"幻灯片放映") != std::wstring::npos ||
           lowerTitle.find(L"放映") != std::wstring::npos;
}

struct WindowSample {
    std::vector<std::pair<HWND, std::wstring>> wpsFrames;  // visible PP12FrameClass windows
    std::vector<std::wstring> shows;                       // lower-cased slide show window titles
    std::vector<DWORD> wppFramePids;                       // wpp.exe PIDs with a visible frame
    bool pptSplash = false;
};

struct EnumCtx {
    WindowSample* sample = nullptr;
    const std::vector<ProcEntry>* pptProcs = nullptr;
};

BOOL CALLBACK EnumProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lp);
    auto* s = ctx->sample;
    if (!IsWindowVisible(hwnd)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return TRUE;

    wchar_t cls[128] = {0};
    GetClassNameW(hwnd, cls, 128);
    if (wcscmp(cls, L"MsoSplash") == 0) {
        for (const auto& p : *ctx->pptProcs) {
            if (p.pid == pid) {
                s->pptSplash = true;
                break;
            }
        }
    }
    wchar_t titleBuf[512] = {0};
    GetWindowTextW(hwnd, titleBuf, 512);
    std::wstring title = titleBuf;

    if (wcscmp(cls, kWpsFrameClass) == 0) {
        s->wpsFrames.emplace_back(hwnd, Trim(title));
        s->wppFramePids.push_back(pid);
        return TRUE;
    }
    const std::wstring lower = ToLowerInvariant(title);
    if (IsSlideShowTitle(lower)) s->shows.push_back(lower);
    return TRUE;
}

bool ContainsPid(const std::vector<DWORD>& pids, DWORD pid) {
    return std::find(pids.begin(), pids.end(), pid) != pids.end();
}

// WPS builds a small hidden Qt helper child inside the frame once the deck has
// finished loading (observed on 12.1.0.26895 32-bit and 12.1.0.30323 64-bit:
// it appears in the same moment the title gains its "[ N ]" marker and stays
// for the lifetime of the window). While a deck is still loading no Qt child
// exists at all. The title marker itself is dropped again when a slide show
// runs/exits and in some re-open paths, so this child is what tells a loaded
// window apart from a loading one.
bool FrameHasLoadedChild(HWND frame) {
    for (HWND ch = GetWindow(frame, GW_CHILD); ch != nullptr; ch = GetWindow(ch, GW_HWNDNEXT)) {
        wchar_t cls[64] = {0};
        GetClassNameW(ch, cls, 64);
        if (wcscmp(cls, L"Qt5QWindowIcon") != 0) continue;
        if (IsWindowVisible(ch)) continue;
        wchar_t cap[64] = {0};
        if (GetWindowTextW(ch, cap, 64) != 0) continue;  // the helper has no caption
        RECT rc{};
        if (!GetWindowRect(ch, &rc)) continue;
        const long w = rc.right - rc.left;
        const long h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0 || w > 200 || h > 48) continue;
        return true;
    }
    return false;
}

}  // namespace

GateState PresentationGate::Sample(ULONGLONG now) {
    const auto wppProcs = FindProcesses(kWpsProcess);
    const auto pptProcs = FindProcesses(kPptProcess);

    WindowSample ws;
    EnumCtx ctx{&ws, &pptProcs};
    EnumWindows(&EnumProc, reinterpret_cast<LPARAM>(&ctx));

    bool wpsLoading = false;
    std::wstring wpsLoadingTitle;
    for (const auto& f : ws.wpsFrames) {
        const std::wstring& title = f.second;
        if (IsReadyWpsTitle(title)) continue;  // loaded edit window
        std::wstring prefix;
        if (IsWpsDocTitle(title, &prefix)) {
            // Loaded window whose title marker is missing (after a slide show,
            // or when WPS re-opened the deck itself): the frame already owns the
            // helper child, so automation is safe.
            if (FrameHasLoadedChild(f.first)) continue;
            bool isShow = false;
            for (const auto& show : ws.shows) {
                if (show.find(prefix) != std::wstring::npos) {
                    isShow = true;
                    break;
                }
            }
            if (!isShow) {
                wpsLoading = true;
                if (wpsLoadingTitle.empty()) wpsLoadingTitle = title;
            }
        }
        // Neutral titles such as "WPS" are start-up/home screens; they are
        // handled by the recent-change rule below.
    }

    docTitles_.clear();
    for (const auto& f : ws.wpsFrames) {
        const std::wstring name = DocNameFromTitle(f.second);
        if (!name.empty() && std::find(docTitles_.begin(), docTitles_.end(), name) == docTitles_.end()) docTitles_.push_back(name);
    }

    // A fresh wpp.exe whose frame window has not appeared yet may already hold
    // a ROT entry for the deck it is loading; stay away from COM.
    bool wpsStarting = false;
    for (const auto& p : wppProcs) {
        if (p.young && !ContainsPid(ws.wppFramePids, p.pid)) {
            wpsStarting = true;
            break;
        }
    }

    // Any new or changed non-ready WPS frame title means the UI is in transition.
    std::unordered_map<HWND, std::wstring> curNonReady;
    for (const auto& f : ws.wpsFrames) {
        if (!IsReadyWpsTitle(f.second)) curNonReady[f.first] = f.second;
    }
    bool changed = !initialized_ || curNonReady.size() != nonReady_.size();
    if (!changed) {
        for (const auto& kv : curNonReady) {
            auto it = nonReady_.find(kv.first);
            if (it == nonReady_.end() || it->second != kv.second) {
                changed = true;
                break;
            }
        }
    }
    nonReady_ = std::move(curNonReady);
    initialized_ = true;

    const bool wpsBusy = wpsLoading || wpsStarting;
    const bool rawBusy = wpsBusy || ws.pptSplash;
    if (rawBusy || changed) blockUntil_ = (std::max)(blockUntil_, now + kQuietMs);
    allowed_ = !rawBusy && now >= blockUntil_;

    if (allowed_) {
        detail_.clear();
        return GateState::Ready;
    }
    if (wpsBusy) {
        detail_ = wpsLoading ? wpsLoadingTitle : L"wpp.exe starting";
        return GateState::WpsBusy;
    }
    if (ws.pptSplash) {
        detail_ = L"splash";
        return GateState::PowerPointBusy;
    }
    detail_ = L"settling";
    return GateState::Settling;
}
