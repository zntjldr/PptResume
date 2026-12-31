// settings_window.h — self-drawn, touch-first settings & record manager.
//
// Three pages: "设置" (start-up, sound, touch layout, auto-skip, compatibility
// note), "记录" (browse / delete / clear saved documents) and "关于" (author
// credit with a clickable link to the developer's Bilibili space + app info).
// Every control is custom-painted and driven by WM_POINTER input so the hit
// areas stay large on a Windows 10 touch screen.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include "settings.h"
#include "store.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

struct SettingsContext {
    Settings* settings = nullptr;
    ResumeStore* store = nullptr;
    std::function<bool()> isAutoStart;
    std::function<bool(bool)> setAutoStart;
    std::function<void()> onSettingsChanged;  // persist settings + refresh tray state
    std::function<void()> onRecordsChanged;   // persist records + refresh tray tip
    std::function<void()> openDataFolder;
};

class SettingsWindow {
public:
    SettingsWindow() = default;
    ~SettingsWindow();

    SettingsWindow(const SettingsWindow&) = delete;
    SettingsWindow& operator=(const SettingsWindow&) = delete;

    // Creates and shows the window, or brings an existing one to the front.
    bool Open(HINSTANCE hInst, const SettingsContext& ctx);

    // Destroys the window if it exists.
    void Close();

    // Re-reads autostart / records / settings and repaints (call when the tray
    // menu changed something while the window is already open).
    void RefreshState();

    // Light refresh used when the background poller changed the record store
    // while the window stays open (new deck closed, page changed, ...).
    void RefreshRecords();

    HWND hwnd() const { return hwnd_; }

private:
    static constexpr int kRowsPerPage = 4;
    static constexpr UINT_PTR kTimerConfirm = 1;

    enum HitId {
        kHitNone = 0,
        kHitClose = 1,
        kHitTabSettings = 2,
        kHitTabRecords = 3,
        kHitAutoStart = 4,
        kHitSound = 5,
        kHitTouchAuto = 10,
        kHitTouchOn = 11,
        kHitTouchOff = 12,
        kHitTime10 = 20,
        kHitTime20 = 21,
        kHitTime30 = 22,
        kHitTimeNever = 23,
        kHitClearAll = 30,
        kHitPrev = 31,
        kHitNext = 32,
        kHitOpenData = 40,
        kHitDone = 41,
        kHitTabAbout = 42,
        kHitAuthor = 43,
        kHitDelete0 = 100,
    };

    struct Hit {
        int id = 0;
        RECT rc{};
    };

    // Layout metrics in DIP, chosen by touch_ in InitMetrics().
    struct Metrics {
        int w = 600;
        int padX = 24;
        int padTop = 22;
        int titleBlock = 44;
        int tabH = 42;
        int tabW = 112;
        int tabGap = 10;
        int cardPadV = 6;
        int cardPadH = 18;
        int rowH = 56;
        int cardGap = 12;
        int segH = 36;
        int segPadX = 12;
        int segMinW = 50;
        int switchW = 52;
        int switchH = 30;
        int btnH = 46;
        int doneW = 128;
        int btnGap = 12;
        int bottomPad = 16;
        int compatH = 56;
        int listHeaderH = 42;
        int recRowH = 58;
        int recRowGap = 8;
        int pagerH = 44;
        int delW = 76;
        int smallBtnH = 38;
        int slop = 18;
    };

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool OnCreate();
    void OnDestroy();
    void OnPaint();
    void Paint(HDC dc);
    void OnTimer();

    void InitMetrics();
    void RebuildFonts();
    void DeleteFonts();
    void BuildCompatText();
    void LayoutPage(HDC dc);
    void Relayout(bool resizeWindow);
    void ApplyLayout(bool resizeWindow);
    void ReloadRecords();
    void Activate(int id);
    void CancelPress();
    void ClearConfirm();
    int TotalRecordPages() const;

    int HitTest(int x, int y) const;
    bool IsWithin(int id, POINT pt, int slop) const;
    int Px(int dip) const;
    int TextWidth(HDC dc, const std::wstring& text, HFONT font) const;

    HWND hwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    SettingsContext ctx_;
    Metrics m_;

    int dpi_ = 96;
    bool touch_ = false;
    int W_ = 0;
    int H_ = 0;
    int page_ = 0;  // 0 = settings, 1 = records, 2 = about

    bool autostart_ = false;
    std::vector<DocRecord> records_;
    int recPage_ = 0;
    ULONGLONG clearConfirmUntil_ = 0;
    std::wstring compatLine1_;
    std::wstring compatLine2_;

    // Layout (pixels)
    RECT rcTitle_{};
    RECT rcClose_{};
    RECT rcTabSettings_{};
    RECT rcTabRecords_{};
    RECT rcTabAbout_{};
    RECT rcCardAuthor_{};
    RECT rcRowAuthor_{};
    RECT rcCardAbout_{};
    RECT rcRowAppName_{};
    RECT rcRowAppHelp_{};
    RECT rcAboutFooter_{};
    RECT rcCardGeneral_{};
    RECT rcRowAutoStart_{};
    RECT rcRowSound_{};
    RECT rcSwitchAuto_{};
    RECT rcSwitchSound_{};
    RECT rcCardPrompt_{};
    RECT rcRowTouch_{};
    RECT rcRowTimeout_{};
    RECT rcTouchTrack_{};
    RECT rcTouchSeg_[3]{};
    RECT rcTimeTrack_{};
    RECT rcTimeSeg_[4]{};
    RECT rcCompat_{};
    RECT rcCardRecords_{};
    RECT rcRecordsHeader_{};
    RECT rcClearAll_{};
    RECT rcRecRows_[kRowsPerPage]{};
    RECT rcDelete_[kRowsPerPage]{};
    RECT rcPager_{};
    RECT rcPrev_{};
    RECT rcNext_{};
    RECT rcDone_{};
    RECT rcOpenData_{};
    std::vector<Hit> hits_;

    // Fonts
    HFONT fTitle_ = nullptr;
    HFONT fSection_ = nullptr;
    HFONT fRow_ = nullptr;
    HFONT fSub_ = nullptr;
    HFONT fBtn_ = nullptr;
    HFONT fSmall_ = nullptr;
    HFONT fSmallBold_ = nullptr;

    // Pointer state
    int hover_ = 0;
    int pressed_ = 0;
    bool pressInside_ = true;
    UINT32 activePointer_ = 0;
    bool pointerTouch_ = false;
    bool refreshPending_ = false;  // records changed while a pointer was held down
};
