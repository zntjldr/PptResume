// prompt_window.h — self-drawn "resume from last page?" popup.
//
// Touch-first design:
//  * WS_EX_NOACTIVATE: the popup never takes the foreground or keyboard focus,
//    so it cannot fight classroom software (e.g. Seewo) for the active window
//    and never interrupts typing in WPS / PowerPoint.
//  * Input arrives through WM_POINTER* (mouse, touch and pen unified), giving
//    instant press feedback and a generous touch slop for fingers.
//  * Two layouts: compact desktop card, or a large touch card with big buttons.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <functional>
#include <string>

struct PromptInfo {
    std::wstring fileName;     // shown under the title
    int page = 1;              // saved page to offer
    int total = 0;             // slide count (0 = unknown)
    int timeoutSeconds = 20;   // auto-skip after this many seconds; <= 0 = never
    bool touchLayout = false;  // use the large touch-optimised card
};

// How the prompt ended. The distinction matters: a tap on a button is an
// explicit user choice (the presentation window may come to the front), while
// StartOver/AutoSkip must never pull another application out of the foreground.
enum class PromptResult {
    JumpBack,   // user tapped "回到第 N 页"
    StartOver,  // user tapped "从头开始"
    AutoSkip,   // countdown ran out or the card was closed without a choice
};

class PromptWindow {
public:
    // Called once when the user (or the timeout) makes a choice.
    using DecideFn = std::function<void(PromptResult result)>;

    PromptWindow() = default;
    ~PromptWindow();

    PromptWindow(const PromptWindow&) = delete;
    PromptWindow& operator=(const PromptWindow&) = delete;

    bool Show(HINSTANCE hInst, const PromptInfo& info, DecideFn onDecide);

    // Closes the window without invoking the callback.
    void Dismiss();

    HWND hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool OnCreate();
    void OnDestroy();
    void OnPaint();
    void Paint(HDC hdc);
    void OnTick();
    void Finish(PromptResult result);
    void CancelPress();
    void Layout(HDC hdc);
    int HitTest(int x, int y) const;
    bool IsWithin(int hit, POINT pt, int slop) const;
    int Px(int dip) const;
    int TextWidth(HDC hdc, const std::wstring& text, HFONT font) const;

    static constexpr UINT_PTR kTimerId = 1;

    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    PromptInfo info_;
    DecideFn onDecide_;
    bool done_ = false;
    bool touch_ = false;
    bool infinite_ = false;

    int dpi_ = 96;
    int W_ = 0;
    int H_ = 0;

    // Pre-rendered strings
    std::wstring title_;
    std::wstring primaryLabel_;
    std::wstring secondaryLabel_;

    // Layout (pixels)
    RECT iconRect_{};
    RECT titleRect_{};
    RECT fileRect_{};
    RECT rcPrimary_{};
    RECT rcSecondary_{};
    RECT rcCountdown_{};
    int textX_ = 0;
    int infoCenterY_ = 0;

    HFONT fTitle_ = nullptr;
    HFONT fSub_ = nullptr;
    HFONT fBody_ = nullptr;
    HFONT fNum_ = nullptr;
    HFONT fBtn_ = nullptr;
    HFONT fSmall_ = nullptr;

    int hover_ = 0;  // 0 none, 1 primary, 2 secondary
    int pressed_ = 0;
    bool pressInside_ = true;
    UINT32 activePointer_ = 0;
    bool pointerTouch_ = false;

    int totalMs_ = 20000;
    int remainingMs_ = 20000;
    ULONGLONG lastTick_ = 0;
};
