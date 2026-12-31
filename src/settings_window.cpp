// settings_window.cpp
#include "settings_window.h"

#include "app_icon.h"
#include "compat.h"
#include "pointer_util.h"
#include "util.h"

#include <shellapi.h>

#include <algorithm>
#include <cstdint>
#include <cwchar>

#ifndef FW_SEMIBOLD
#define FW_SEMIBOLD 600
#endif

namespace {

constexpr wchar_t kClassName[] = L"PptResume.Settings.{C3E5F7A9-2B4D-4F6A-8C0E-1D3F5A7B9C24}";
constexpr wchar_t kWindowTitle[] = L"演示续播助手 - 设置";

// About page: author credit + external link. Clicking the author name (or the
// "打开主页" pill) opens the developer's Bilibili space in the default browser.
constexpr wchar_t kAppVersion[] = L"1.5.1";
constexpr wchar_t kAuthorName[] = L"天际与星辰";
constexpr wchar_t kAuthorAccount[] = L"哔哩哔哩 · 天际与星辰的个人空间";
constexpr wchar_t kAuthorUrl[] = L"https://b23.tv/VGTxehf";
constexpr wchar_t kAuthorOpenLabel[] = L"打开主页";

constexpr COLORREF kBg = RGB(248, 250, 252);
constexpr COLORREF kCard = RGB(255, 255, 255);
constexpr COLORREF kBorder = RGB(226, 232, 240);
constexpr COLORREF kRowBorder = RGB(238, 242, 247);
constexpr COLORREF kHairline = RGB(241, 245, 249);
constexpr COLORREF kTextDark = RGB(15, 23, 42);
constexpr COLORREF kTextBody = RGB(51, 65, 85);
constexpr COLORREF kTextMuted = RGB(100, 116, 139);
constexpr COLORREF kTextFaint = RGB(148, 163, 184);
constexpr COLORREF kTextDisabled = RGB(203, 213, 225);
constexpr COLORREF kAccent = RGB(37, 99, 235);
constexpr COLORREF kAccentHover = RGB(29, 78, 216);
constexpr COLORREF kAccentPressed = RGB(30, 64, 175);
constexpr COLORREF kTrack = RGB(241, 245, 249);
constexpr COLORREF kSegHover = RGB(226, 232, 240);
constexpr COLORREF kSegDown = RGB(203, 213, 225);
constexpr COLORREF kOffTrack = RGB(203, 213, 225);
constexpr COLORREF kOffTrackHot = RGB(148, 163, 184);
constexpr COLORREF kRed = RGB(220, 38, 38);
constexpr COLORREF kRedHover = RGB(185, 28, 28);
constexpr COLORREF kRedPressed = RGB(153, 27, 27);
constexpr COLORREF kRedSoft = RGB(254, 242, 242);
constexpr COLORREF kRedSoftDown = RGB(254, 226, 226);
constexpr COLORREF kRedBorder = RGB(252, 165, 165);
constexpr COLORREF kRedBorderHot = RGB(248, 113, 113);

// User-initiated window (tray tap or --settings): raise it above whatever is
// on screen and activate it. A brief topmost flip is enough; no input-queue
// attachment is needed for our own foreground window.
void BringToFront(HWND hwnd) {
    if (!hwnd || GetForegroundWindow() == hwnd) return;
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
}

RECT MonitorWorkArea(HMONITOR mon) {
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) work = mi.rcWork;
    return work;
}

long long NowUnixSeconds() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui;
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    return static_cast<long long>((ui.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

std::wstring FormatRelativeTime(long long ts) {
    long long diff = NowUnixSeconds() - ts;
    if (diff < 0) diff = 0;
    if (diff < 60) return L"刚刚";
    if (diff < 3600) return WFormat(L"%d 分钟前", static_cast<int>(diff / 60));
    if (diff < 86400) return WFormat(L"%d 小时前", static_cast<int>(diff / 3600));
    if (diff < 86400LL * 7) return WFormat(L"%d 天前", static_cast<int>(diff / 86400));
    ULARGE_INTEGER u;
    u.QuadPart = static_cast<unsigned long long>(ts) * 10000000ULL + 116444736000000000ULL;
    FILETIME ft{u.LowPart, u.HighPart};
    FILETIME local{};
    SYSTEMTIME st{};
    if (FileTimeToLocalFileTime(&ft, &local) && FileTimeToSystemTime(&local, &st)) {
        return WFormat(L"%d-%02d-%02d", static_cast<int>(st.wYear), static_cast<int>(st.wMonth), static_cast<int>(st.wDay));
    }
    return L"";
}

}  // namespace

SettingsWindow::~SettingsWindow() {
    Close();
}

int SettingsWindow::Px(int dip) const {
    return MulDiv(dip, dpi_, 96);
}

int SettingsWindow::TextWidth(HDC dc, const std::wstring& text, HFONT font) const {
    if (!dc || !font || text.empty()) return 0;
    HGDIOBJ old = SelectObject(dc, font);
    SIZE sz{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &sz);
    SelectObject(dc, old);
    return sz.cx;
}

void SettingsWindow::ClearConfirm() {
    clearConfirmUntil_ = 0;
    if (hwnd_) KillTimer(hwnd_, kTimerConfirm);
}

int SettingsWindow::TotalRecordPages() const {
    if (records_.empty()) return 1;
    return static_cast<int>((records_.size() + kRowsPerPage - 1) / kRowsPerPage);
}

void SettingsWindow::ReloadRecords() {
    records_ = ctx_.store ? ctx_.store->SortedByUpdatedDesc() : std::vector<DocRecord>{};
    const int tp = TotalRecordPages();
    if (recPage_ >= tp) recPage_ = tp - 1;
    if (recPage_ < 0) recPage_ = 0;
}

void SettingsWindow::InitMetrics() {
    Metrics m;
    if (touch_) {
        m.w = 680;
        m.padX = 28;
        m.padTop = 22;
        m.titleBlock = 46;
        m.tabH = 48;
        m.tabW = 132;
        m.tabGap = 10;
        m.cardPadV = 6;
        m.cardPadH = 20;
        m.rowH = 62;
        m.cardGap = 12;
        m.segH = 44;
        m.segPadX = 16;
        m.segMinW = 62;
        m.switchW = 64;
        m.switchH = 36;
        m.btnH = 52;
        m.doneW = 152;
        m.btnGap = 12;
        m.bottomPad = 16;
        m.compatH = 60;
        m.listHeaderH = 46;
        m.recRowH = 68;
        m.recRowGap = 10;
        m.pagerH = 48;
        m.delW = 92;
        m.smallBtnH = 48;
        m.slop = 18;
    } else {
        m.w = 600;
        m.padX = 24;
        m.padTop = 22;
        m.titleBlock = 44;
        m.tabH = 42;
        m.tabW = 112;
        m.tabGap = 10;
        m.cardPadV = 6;
        m.cardPadH = 18;
        m.rowH = 56;
        m.cardGap = 12;
        m.segH = 36;
        m.segPadX = 12;
        m.segMinW = 50;
        m.switchW = 52;
        m.switchH = 30;
        m.btnH = 46;
        m.doneW = 128;
        m.btnGap = 12;
        m.bottomPad = 16;
        m.compatH = 56;
        m.listHeaderH = 42;
        m.recRowH = 58;
        m.recRowGap = 8;
        m.pagerH = 44;
        m.delW = 76;
        m.smallBtnH = 38;
        m.slop = 18;
    }
    m_ = m;
}

void SettingsWindow::DeleteFonts() {
    auto del = [](HFONT& f) {
        if (f) {
            DeleteObject(f);
            f = nullptr;
        }
    };
    del(fTitle_);
    del(fSection_);
    del(fRow_);
    del(fSub_);
    del(fBtn_);
    del(fSmall_);
    del(fSmallBold_);
}

void SettingsWindow::RebuildFonts() {
    DeleteFonts();
    auto make = [&](int px, int weight) -> HFONT {
        return CreateFontW(-MulDiv(px, dpi_, 96), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    };
    if (touch_) {
        fTitle_ = make(24, FW_SEMIBOLD);
        fSection_ = make(17, FW_SEMIBOLD);
        fRow_ = make(17, FW_SEMIBOLD);
        fSub_ = make(13, FW_NORMAL);
        fBtn_ = make(15, FW_SEMIBOLD);
        fSmall_ = make(14, FW_NORMAL);
        fSmallBold_ = make(14, FW_SEMIBOLD);
    } else {
        fTitle_ = make(22, FW_SEMIBOLD);
        fSection_ = make(15, FW_SEMIBOLD);
        fRow_ = make(15, FW_SEMIBOLD);
        fSub_ = make(12, FW_NORMAL);
        fBtn_ = make(14, FW_SEMIBOLD);
        fSmall_ = make(13, FW_NORMAL);
        fSmallBold_ = make(13, FW_SEMIBOLD);
    }
}

void SettingsWindow::BuildCompatText() {
    auto procs = DetectSeewoProcesses();
    if (procs.empty()) {
        compatLine1_ = L"希沃兼容检查：未检测到希沃课堂助手进程";
    } else {
        std::wstring seen = procs[0];
        if (procs.size() > 1) seen += WFormat(L" 等 %zu 个", procs.size());
        compatLine1_ = WFormat(L"希沃兼容检查：检测到 %s（独立共存，互不干扰）", seen.c_str());
    }
    compatLine2_ = L"无全局钩子 · 无系统热键 · 不抢前台焦点 · 不注入演示软件";
}

LRESULT CALLBACK SettingsWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<SettingsWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
    }
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->Handle(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool SettingsWindow::Open(HINSTANCE hInst, const SettingsContext& ctx) {
    if (hwnd_) {
        ctx_ = ctx;
        RefreshState();
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        BringToFront(hwnd_);
        return true;
    }
    if (!ctx.settings) return false;
    ctx_ = ctx;
    hInst_ = hInst;
    touch_ = UseTouchLayout(*ctx_.settings);
    autostart_ = ctx_.isAutoStart ? ctx_.isAutoStart() : false;

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
        wc.lpfnWndProc = &SettingsWindow::StaticWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = CreateSlideAppIcon(64);
        wc.hIconSm = CreateSlideAppIcon(20);
        wc.lpszClassName = kClassName;
        if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        registered = true;
    }

    page_ = 0;
    recPage_ = 0;
    clearConfirmUntil_ = 0;
    hover_ = 0;
    pressed_ = 0;
    activePointer_ = 0;
    pressInside_ = true;

    // Create the window directly on the monitor under the cursor so WM_CREATE
    // picks up that monitor's DPI, then centre it on the same work area.
    POINT cur{};
    GetCursorPos(&cur);
    HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
    RECT work = MonitorWorkArea(mon);

    hwnd_ = CreateWindowExW(WS_EX_APPWINDOW, kClassName, kWindowTitle, WS_POPUP | WS_SYSMENU, work.left, work.top, 10, 10, nullptr, nullptr,
                            hInst, this);
    if (!hwnd_) return false;

    int x = work.left + ((work.right - work.left) - W_) / 2;
    int y = work.top + ((work.bottom - work.top) - H_) / 2;
    if (x < work.left) x = work.left;
    if (y < work.top) y = work.top;
    SetWindowPos(hwnd_, HWND_TOP, x, y, W_, H_, SWP_SHOWWINDOW);
    BringToFront(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void SettingsWindow::Close() {
    HWND h = hwnd_;
    if (h) DestroyWindow(h);  // WM_DESTROY clears hwnd_
}

void SettingsWindow::RefreshState() {
    if (!hwnd_) return;
    if (ctx_.settings) {
        const bool newTouch = UseTouchLayout(*ctx_.settings);
        if (newTouch != touch_) {
            touch_ = newTouch;
            RebuildFonts();
        }
    }
    if (ctx_.isAutoStart) autostart_ = ctx_.isAutoStart();
    ClearConfirm();
    ReloadRecords();
    BuildCompatText();
    InitMetrics();
    Relayout(true);
}

void SettingsWindow::RefreshRecords() {
    if (!hwnd_) return;
    // Never rebuild the hit rectangles while a finger is still down: the
    // release would otherwise be matched against a reordered list.
    if (pressed_ != 0 || activePointer_ != 0) {
        refreshPending_ = true;
        return;
    }
    ReloadRecords();
    if (records_.empty()) ClearConfirm();
    Relayout(false);
}

bool SettingsWindow::OnCreate() {
    dpi_ = 96;
    UINT d = GetDpiForWindow(hwnd_);
    if (d >= 72 && d <= 480) dpi_ = static_cast<int>(d);
    InitMetrics();
    RebuildFonts();
    ReloadRecords();
    BuildCompatText();

    HDC dc = GetDC(hwnd_);
    LayoutPage(dc);
    ReleaseDC(hwnd_, dc);
    ApplyLayout(false);
    return true;
}

void SettingsWindow::OnDestroy() {
    if (hwnd_) KillTimer(hwnd_, kTimerConfirm);
    DeleteFonts();
    hwnd_ = nullptr;
    activePointer_ = 0;
    pressed_ = 0;
    hover_ = 0;
    clearConfirmUntil_ = 0;
    refreshPending_ = false;
}

void SettingsWindow::OnTimer() {
    if (clearConfirmUntil_ != 0 && GetTickCount64() >= clearConfirmUntil_) {
        clearConfirmUntil_ = 0;
        if (hwnd_) {
            KillTimer(hwnd_, kTimerConfirm);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void SettingsWindow::ApplyLayout(bool resizeWindow) {
    if (!hwnd_) return;
    int radius = Px(touch_ ? 40 : 36);
    HRGN rgn = CreateRoundRectRgn(0, 0, W_ + 1, H_ + 1, radius, radius);
    if (rgn && !SetWindowRgn(hwnd_, rgn, FALSE)) DeleteObject(rgn);
    if (resizeWindow) {
        RECT wr{};
        GetWindowRect(hwnd_, &wr);
        RECT work = MonitorWorkArea(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST));
        int x = wr.left;
        int y = wr.top;
        if (x + W_ > work.right) x = work.right - W_;
        if (y + H_ > work.bottom) y = work.bottom - H_;
        if (x < work.left) x = work.left;
        if (y < work.top) y = work.top;
        SetWindowPos(hwnd_, nullptr, x, y, W_, H_, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::Relayout(bool resizeWindow) {
    if (!hwnd_) return;
    HDC dc = GetDC(hwnd_);
    LayoutPage(dc);
    ReleaseDC(hwnd_, dc);
    ApplyLayout(resizeWindow);
}

void SettingsWindow::LayoutPage(HDC dc) {
    hits_.clear();
    const int W = Px(m_.w);
    W_ = W;
    const int padX = Px(m_.padX);
    int y = Px(m_.padTop);
    const int cardL = padX;
    const int cardR = W - padX;
    const int cardPadV = Px(m_.cardPadV);
    const int cardPadH = Px(m_.cardPadH);
    const int rowH = Px(m_.rowH);
    const int btnH = Px(m_.btnH);
    const int gap = Px(m_.cardGap);

    // ---- Title + close -------------------------------------------------------
    const int closeD = Px(m_.titleBlock);
    rcClose_ = {W - padX - closeD, y, W - padX, y + closeD};
    rcTitle_ = {padX, y, rcClose_.left - Px(8), y + closeD};
    hits_.push_back({kHitClose, rcClose_});
    y += Px(m_.titleBlock);

    // ---- Tabs ----------------------------------------------------------------
    const int tabH = Px(m_.tabH);
    const int tabW = Px(m_.tabW);
    rcTabSettings_ = {padX, y, padX + tabW, y + tabH};
    rcTabRecords_ = {rcTabSettings_.right + Px(8), y, rcTabSettings_.right + Px(8) + tabW, y + tabH};
    rcTabAbout_ = {rcTabRecords_.right + Px(8), y, rcTabRecords_.right + Px(8) + tabW, y + tabH};
    hits_.push_back({kHitTabSettings, rcTabSettings_});
    hits_.push_back({kHitTabRecords, rcTabRecords_});
    hits_.push_back({kHitTabAbout, rcTabAbout_});
    y += tabH + Px(m_.tabGap);

    auto layoutSegs = [&](const RECT& row, const std::vector<std::wstring>& labels, int firstId, RECT* outSegs, RECT& outTrack) {
        const int segH = Px(m_.segH);
        const int innerPad = Px(3);
        const int segGap = Px(2);
        const int n = static_cast<int>(labels.size());
        std::vector<int> ws(static_cast<size_t>(n));
        int wSum = innerPad * 2 + segGap * (n - 1);
        for (int i = 0; i < n; ++i) {
            ws[static_cast<size_t>(i)] = std::max(TextWidth(dc, labels[static_cast<size_t>(i)], fBtn_) + Px(m_.segPadX) * 2, Px(m_.segMinW));
            wSum += ws[static_cast<size_t>(i)];
        }
        const int right = row.right - cardPadH;
        const int left = right - wSum;
        outTrack = {left, row.top + ((row.bottom - row.top) - segH) / 2, right, 0};
        outTrack.bottom = outTrack.top + segH;
        int x = left + innerPad;
        const int innerH = segH - innerPad * 2;
        for (int i = 0; i < n; ++i) {
            const int top = outTrack.top + innerPad;
            outSegs[i] = {x, top, x + ws[static_cast<size_t>(i)], top + innerH};
            hits_.push_back({firstId + i, RECT{outSegs[i].left, outTrack.top, outSegs[i].right, outTrack.bottom}});
            x += ws[static_cast<size_t>(i)] + segGap;
        }
    };

    if (page_ == 0) {
        // ---- Card 1: general -------------------------------------------------
        rcCardGeneral_ = {cardL, y, cardR, y + cardPadV * 2 + rowH * 2};
        const int gTop = rcCardGeneral_.top + cardPadV;
        rcRowAutoStart_ = {cardL, gTop, cardR, gTop + rowH};
        rcRowSound_ = {cardL, gTop + rowH, cardR, gTop + rowH * 2};
        hits_.push_back({kHitAutoStart, rcRowAutoStart_});
        hits_.push_back({kHitSound, rcRowSound_});
        const int swW = Px(m_.switchW), swH = Px(m_.switchH);
        rcSwitchAuto_ = {rcRowAutoStart_.right - cardPadH - swW, rcRowAutoStart_.top + (rowH - swH) / 2, rcRowAutoStart_.right - cardPadH,
                         rcRowAutoStart_.top + (rowH - swH) / 2 + swH};
        rcSwitchSound_ = {rcRowSound_.right - cardPadH - swW, rcRowSound_.top + (rowH - swH) / 2, rcRowSound_.right - cardPadH,
                          rcRowSound_.top + (rowH - swH) / 2 + swH};
        y = rcCardGeneral_.bottom + gap;

        // ---- Card 2: resume prompt ------------------------------------------
        rcCardPrompt_ = {cardL, y, cardR, y + cardPadV * 2 + rowH * 2};
        const int pTop = rcCardPrompt_.top + cardPadV;
        rcRowTouch_ = {cardL, pTop, cardR, pTop + rowH};
        rcRowTimeout_ = {cardL, pTop + rowH, cardR, pTop + rowH * 2};
        layoutSegs(rcRowTouch_, {L"自动", L"开启", L"关闭"}, kHitTouchAuto, rcTouchSeg_, rcTouchTrack_);
        layoutSegs(rcRowTimeout_, {L"10 秒", L"20 秒", L"30 秒", L"不收起"}, kHitTime10, rcTimeSeg_, rcTimeTrack_);
        y = rcCardPrompt_.bottom + gap;

        // ---- Compatibility card ----------------------------------------------
        rcCompat_ = {cardL, y, cardR, y + Px(m_.compatH)};
        H_ = rcCompat_.bottom + Px(m_.btnGap) + btnH + Px(m_.bottomPad);
    } else if (page_ == 2) {
        // ---- About page: author card (clickable) + app info card ---------------
        rcCardAuthor_ = {cardL, y, cardR, y + cardPadV * 2 + rowH * 2};
        const int aTop = rcCardAuthor_.top + cardPadV;
        rcRowAuthor_ = {cardL, aTop, cardR, aTop + rowH * 2};
        hits_.push_back({kHitAuthor, rcRowAuthor_});
        y = rcCardAuthor_.bottom + gap;

        rcCardAbout_ = {cardL, y, cardR, y + cardPadV * 2 + rowH * 2};
        const int iTop = rcCardAbout_.top + cardPadV;
        rcRowAppName_ = {cardL, iTop, cardR, iTop + rowH};
        rcRowAppHelp_ = {cardL, iTop + rowH, cardR, iTop + rowH * 2};
        y = rcCardAbout_.bottom + gap;

        rcAboutFooter_ = {cardL, y, cardR, y + Px(touch_ ? 24 : 22)};
        H_ = rcAboutFooter_.bottom + Px(14) + btnH + Px(m_.bottomPad);
    } else {
        // ---- Records card (height fixed by kRowsPerPage) -------------------------
        const int listHeaderH = Px(m_.listHeaderH);
        const int recRowH = Px(m_.recRowH);
        const int recRowGap = Px(m_.recRowGap);
        const int pagerH = Px(m_.pagerH);
        const int rowsTop = y + cardPadV + listHeaderH + Px(6);
        const int rowsBottom = rowsTop + kRowsPerPage * recRowH + (kRowsPerPage - 1) * recRowGap;
        const int pagerTop = rowsBottom + Px(8);
        const int cardBottom = pagerTop + pagerH + cardPadV;
        rcCardRecords_ = {cardL, y, cardR, cardBottom};
        H_ = cardBottom + gap + btnH + Px(m_.bottomPad);

        rcRecordsHeader_ = {cardL + cardPadH, y + cardPadV, cardR - cardPadH, y + cardPadV + listHeaderH};
        const int clearW = std::max(TextWidth(dc, L"清空全部", fBtn_), TextWidth(dc, L"再点一次确认清空", fBtn_)) + Px(14) * 2;
        const int clearH = Px(m_.smallBtnH);
        rcClearAll_ = {rcRecordsHeader_.right - clearW, rcRecordsHeader_.top + (listHeaderH - clearH) / 2, rcRecordsHeader_.right,
                       rcRecordsHeader_.top + (listHeaderH + clearH) / 2};
        if (!records_.empty()) hits_.push_back({kHitClearAll, rcClearAll_});

        const int delW = Px(m_.delW);
        const int delH = Px(m_.smallBtnH);
        const int startIdx = recPage_ * kRowsPerPage;
        for (int i = 0; i < kRowsPerPage; ++i) {
            const int top = rowsTop + i * (recRowH + recRowGap);
            rcRecRows_[i] = {cardL + cardPadH, top, cardR - cardPadH, top + recRowH};
            rcDelete_[i] = {rcRecRows_[i].right - Px(12) - delW, top + (recRowH - delH) / 2, rcRecRows_[i].right - Px(12),
                            top + (recRowH + delH) / 2};
            if (startIdx + i < static_cast<int>(records_.size())) hits_.push_back({kHitDelete0 + i, rcDelete_[i]});
        }

        rcPager_ = {cardL + cardPadH, pagerTop, cardR - cardPadH, pagerTop + pagerH};
        const int pbtnH = Px(m_.smallBtnH);
        const int prevW = TextWidth(dc, L"上一页", fBtn_) + Px(16) * 2;
        const int nextW = TextWidth(dc, L"下一页", fBtn_) + Px(16) * 2;
        const int pbtnTop = rcPager_.top + (pagerH - pbtnH) / 2;
        rcPrev_ = {rcPager_.left, pbtnTop, rcPager_.left + prevW, pbtnTop + pbtnH};
        rcNext_ = {rcPrev_.right + Px(8), pbtnTop, rcPrev_.right + Px(8) + nextW, pbtnTop + pbtnH};
        const int total = TotalRecordPages();
        if (!records_.empty() && recPage_ > 0) hits_.push_back({kHitPrev, rcPrev_});
        if (!records_.empty() && recPage_ + 1 < total) hits_.push_back({kHitNext, rcNext_});
    }

    // ---- Bottom button row (both pages) ---------------------------------------
    const int doneW = Px(m_.doneW);
    const int btnTop = H_ - Px(m_.bottomPad) - btnH;
    rcDone_ = {cardR - doneW, btnTop, cardR, btnTop + btnH};
    hits_.push_back({kHitDone, rcDone_});
    const int ghostW = TextWidth(dc, L"打开数据文件夹", fBtn_) + Px(16) * 2;
    rcOpenData_ = {rcDone_.left - Px(10) - ghostW, btnTop, rcDone_.left - Px(10), btnTop + btnH};
    hits_.push_back({kHitOpenData, rcOpenData_});
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

int SettingsWindow::HitTest(int x, int y) const {
    POINT pt{x, y};
    for (const auto& h : hits_) {
        if (PtInRect(&h.rc, pt)) return h.id;
    }
    return 0;
}

bool SettingsWindow::IsWithin(int id, POINT pt, int slop) const {
    for (const auto& h : hits_) {
        if (h.id != id) continue;
        return pt.x >= h.rc.left - slop && pt.x <= h.rc.right + slop && pt.y >= h.rc.top - slop && pt.y <= h.rc.bottom + slop;
    }
    return false;
}

void SettingsWindow::CancelPress() {
    if (pressed_ == 0 && activePointer_ == 0) return;
    pressed_ = 0;
    activePointer_ = 0;
    pressInside_ = true;
    if (hwnd_) {
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (refreshPending_) {
            refreshPending_ = false;
            RefreshRecords();
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SettingsWindow::Activate(int id) {
    if (!ctx_.settings) return;
    Settings& s = *ctx_.settings;

    if (id == kHitClose || id == kHitDone) {
        Close();
        return;
    }
    if (id == kHitTabSettings) {
        if (page_ != 0) {
            page_ = 0;
            ClearConfirm();
            Relayout(true);
        }
        return;
    }
    if (id == kHitTabRecords) {
        if (page_ != 1) {
            page_ = 1;
            ClearConfirm();
            ReloadRecords();
            Relayout(true);
        }
        return;
    }
    if (id == kHitTabAbout) {
        if (page_ != 2) {
            page_ = 2;
            ClearConfirm();
            Relayout(true);
        }
        return;
    }
    if (id == kHitOpenData) {
        if (ctx_.openDataFolder) ctx_.openDataFolder();
        return;
    }
    if (page_ == 2) {
        if (id == kHitAuthor) {
            HINSTANCE r = ShellExecuteW(hwnd_, L"open", kAuthorUrl, nullptr, nullptr, SW_SHOWNORMAL);
            const bool ok = reinterpret_cast<INT_PTR>(r) > 32;
            LogFormat(L"settings: open author page (%s): %s", ok ? L"ok" : L"failed", kAuthorUrl);
            if (!ok) {
                MessageBoxW(hwnd_, L"无法打开默认浏览器，请手动访问：\nhttps://b23.tv/VGTxehf", L"演示续播助手", MB_OK | MB_ICONINFORMATION);
            }
        }
        return;
    }

    if (page_ == 0) {
        if (id == kHitAutoStart) {
            const bool want = !autostart_;
            const bool ok = ctx_.setAutoStart ? ctx_.setAutoStart(want) : false;
            if (!ok) {
                MessageBoxW(hwnd_, L"无法写入开机启动项（注册表 HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run）。", L"演示续播助手",
                            MB_OK | MB_ICONWARNING);
            }
            if (ctx_.isAutoStart) autostart_ = ctx_.isAutoStart();
            LogFormat(L"settings: autostart=%s", autostart_ ? L"on" : L"off");
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (id == kHitSound) {
            s.sound = !s.sound;
            LogFormat(L"settings: sound=%s", s.sound ? L"on" : L"off");
            if (ctx_.onSettingsChanged) ctx_.onSettingsChanged();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (id >= kHitTouchAuto && id <= kHitTouchOff) {
            const int mode = id - kHitTouchAuto;
            if (s.touchMode != mode) {
                s.touchMode = mode;
                LogFormat(L"settings: touchMode=%d", mode);
                if (ctx_.onSettingsChanged) ctx_.onSettingsChanged();
                const bool newTouch = UseTouchLayout(s);
                if (newTouch != touch_) {
                    touch_ = newTouch;
                    InitMetrics();
                    RebuildFonts();
                }
                Relayout(true);
            }
            return;
        }
        if (id >= kHitTime10 && id <= kHitTimeNever) {
            static const int kValues[4] = {10, 20, 30, 0};
            const int v = kValues[id - kHitTime10];
            if (s.timeoutSeconds != v) {
                s.timeoutSeconds = v;
                LogFormat(L"settings: timeoutSeconds=%d", v);
                if (ctx_.onSettingsChanged) ctx_.onSettingsChanged();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return;
        }
        return;
    }

    // ---- Records page ---------------------------------------------------------
    if (id == kHitClearAll) {
        if (records_.empty()) return;
        const ULONGLONG now = GetTickCount64();
        if (clearConfirmUntil_ != 0 && now < clearConfirmUntil_) {
            ClearConfirm();
            const size_t n = records_.size();
            if (ctx_.store) {
                for (const auto& rec : records_) ctx_.store->Erase(rec.path);
            }
            LogFormat(L"settings: cleared all %zu record(s)", n);
            ReloadRecords();
            if (ctx_.onRecordsChanged) ctx_.onRecordsChanged();
            Relayout(false);
        } else {
            clearConfirmUntil_ = now + 3000;
            SetTimer(hwnd_, kTimerConfirm, 200, nullptr);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (id == kHitPrev) {
        if (recPage_ > 0) {
            recPage_--;
            ClearConfirm();
            Relayout(false);
        }
        return;
    }
    if (id == kHitNext) {
        if (recPage_ + 1 < TotalRecordPages()) {
            recPage_++;
            ClearConfirm();
            Relayout(false);
        }
        return;
    }
    if (id >= kHitDelete0 && id < kHitDelete0 + kRowsPerPage) {
        const int idx = recPage_ * kRowsPerPage + (id - kHitDelete0);
        if (idx >= 0 && idx < static_cast<int>(records_.size())) {
            const std::wstring path = records_[static_cast<size_t>(idx)].path;
            if (ctx_.store) ctx_.store->Erase(path);
            LogFormat(L"settings: deleted record: %s", path.c_str());
            ClearConfirm();
            ReloadRecords();
            if (ctx_.onRecordsChanged) ctx_.onRecordsChanged();
            Relayout(false);
        }
        return;
    }
}

LRESULT SettingsWindow::Handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            return OnCreate() ? 0 : -1;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            OnPaint();
            return 0;
        case WM_TIMER:
            if (wParam == kTimerConfirm) {
                OnTimer();
                return 0;
            }
            break;
        case WM_POINTERDOWN: {
            if (GetForegroundWindow() != hwnd) SetForegroundWindow(hwnd);
            if (activePointer_ != 0) return 0;
            const UINT32 id = PointerIdFromWParam(wParam);
            POINT pt{};
            if (!PointerClientPos(hwnd, id, pt)) return 0;
            const int h = HitTest(pt.x, pt.y);
            if (h != 0) {
                pressed_ = h;
                pressInside_ = true;
                activePointer_ = id;
                pointerTouch_ = PointerIsTouch(id);
                hover_ = 0;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_POINTERUPDATE: {
            const UINT32 id = PointerIdFromWParam(wParam);
            POINT pt{};
            if (!PointerClientPos(hwnd, id, pt)) return 0;
            if (activePointer_ == id) {
                const int slop = pointerTouch_ ? Px(m_.slop) : 0;
                const bool inside = IsWithin(pressed_, pt, slop);
                if (inside != pressInside_) {
                    pressInside_ = inside;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            } else if (activePointer_ == 0 && !PointerIsTouch(id)) {
                const int h = HitTest(pt.x, pt.y);
                if (h != hover_) {
                    hover_ = h;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_POINTERUP: {
            const UINT32 id = PointerIdFromWParam(wParam);
            if (activePointer_ != id || pressed_ == 0) return 0;
            POINT pt{};
            const bool have = PointerClientPos(hwnd, id, pt);
            const int was = pressed_;
            const int slop = pointerTouch_ ? Px(m_.slop) : 0;
            const int cur = have ? HitTest(pt.x, pt.y) : 0;
            const bool fire = have && (cur == was || (cur == 0 && IsWithin(was, pt, slop)));
            pressed_ = 0;
            activePointer_ = 0;
            pressInside_ = true;
            if (GetCapture() == hwnd) ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            if (fire) Activate(was);
            if (refreshPending_) {
                refreshPending_ = false;
                RefreshRecords();
            }
            return 0;
        }
        case WM_POINTERLEAVE:
            if (hover_ != 0) {
                hover_ = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_POINTERCAPTURECHANGED:
        case WM_CAPTURECHANGED:
            CancelPress();
            return 0;
        case WM_POINTERWHEEL: {
            if (page_ == 1) {
                const int delta = PointerWheelDelta(wParam);
                if (delta > 0 && recPage_ > 0) {
                    recPage_--;
                    Relayout(false);
                } else if (delta < 0 && recPage_ + 1 < TotalRecordPages()) {
                    recPage_++;
                    Relayout(false);
                }
            }
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                SetCursor(LoadCursorW(nullptr, HitTest(pt.x, pt.y) != 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                Close();
                return 0;
            }
            break;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            OnDestroy();
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------

void SettingsWindow::OnPaint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd_, &ps);
    RECT rc;
    GetClientRect(hwnd_, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w > 0 && h > 0) {
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
        HGDIOBJ old = SelectObject(mem, bmp);
        Paint(mem);
        BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
    }
    EndPaint(hwnd_, &ps);
}

void SettingsWindow::Paint(HDC dc) {
    SetBkMode(dc, TRANSPARENT);

    RECT all{0, 0, W_, H_};
    HBRUSH bgBr = CreateSolidBrush(kBg);
    FillRect(dc, &all, bgBr);
    DeleteObject(bgBr);

    // ---- Drawing helpers -------------------------------------------------------
    auto fillRound = [&](const RECT& r, int ellipsePx, COLORREF fill, COLORREF border, int borderDip) {
        HBRUSH br = CreateSolidBrush(fill);
        HPEN pen = borderDip > 0 ? CreatePen(PS_SOLID, std::max(1, Px(borderDip)), border) : nullptr;
        HGDIOBJ oldBr = SelectObject(dc, br);
        HGDIOBJ oldPen = pen ? SelectObject(dc, pen) : nullptr;
        const int d = std::max(1, ellipsePx);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, d, d);
        SelectObject(dc, oldBr);
        if (oldPen) SelectObject(dc, oldPen);
        DeleteObject(br);
        if (pen) DeleteObject(pen);
    };
    auto text = [&](const RECT& r, const std::wstring& s, HFONT f, COLORREF c, UINT flags) {
        HGDIOBJ old = SelectObject(dc, f);
        SetTextColor(dc, c);
        RECT rr = r;
        DrawTextW(dc, s.c_str(), -1, &rr, flags | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
    };
    auto hline = [&](int x1, int x2, int y, COLORREF c) {
        HPEN pen = CreatePen(PS_SOLID, 1, c);
        HGDIOBJ op = SelectObject(dc, pen);
        MoveToEx(dc, x1, y, nullptr);
        LineTo(dc, x2, y);
        SelectObject(dc, op);
        DeleteObject(pen);
    };
    auto paintCard = [&](const RECT& r) { fillRound(r, Px(32), kCard, kBorder, 1); };

    const int cardPadH = Px(m_.cardPadH);

    // ---- Background cards (behind everything else) ------------------------------
    if (page_ == 0) {
        paintCard(rcCardGeneral_);
        paintCard(rcCardPrompt_);
        paintCard(rcCompat_);
    } else if (page_ == 2) {
        paintCard(rcCardAuthor_);
        paintCard(rcCardAbout_);
    } else {
        paintCard(rcCardRecords_);
    }

    // ---- Title + close ---------------------------------------------------------
    text(rcTitle_, page_ == 0 ? L"设置" : (page_ == 1 ? L"记录" : L"关于"), fTitle_, kTextDark, DT_LEFT | DT_VCENTER);
    {
        const bool hov = hover_ == kHitClose;
        const bool dn = pressed_ == kHitClose && pressInside_;
        if (hov || dn) fillRound(rcClose_, Px(24), dn ? kSegHover : kHairline, kBorder, 0);
        const int cx = (rcClose_.left + rcClose_.right) / 2;
        const int cy = (rcClose_.top + rcClose_.bottom) / 2;
        const int r = Px(touch_ ? 8 : 7);
        HPEN pen = CreatePen(PS_SOLID, std::max(1, Px(2)), RGB(71, 85, 105));
        HGDIOBJ op = SelectObject(dc, pen);
        MoveToEx(dc, cx - r, cy - r, nullptr);
        LineTo(dc, cx + r + 1, cy + r + 1);
        MoveToEx(dc, cx + r, cy - r, nullptr);
        LineTo(dc, cx - r - 1, cy + r + 1);
        SelectObject(dc, op);
        DeleteObject(pen);
    }

    // ---- Tabs --------------------------------------------------------------------
    {
        auto paintTab = [&](const RECT& r, const std::wstring& label, bool active, int id) {
            const bool hov = hover_ == id;
            const bool dn = pressed_ == id && pressInside_;
            if (active) {
                const COLORREF fill = dn ? kAccentPressed : (hov ? kAccentHover : kAccent);
                fillRound(r, r.bottom - r.top, fill, fill, 0);
                text(r, label, fBtn_, RGB(255, 255, 255), DT_CENTER | DT_VCENTER);
            } else {
                const COLORREF fill = dn ? kSegHover : (hov ? kHairline : kCard);
                fillRound(r, r.bottom - r.top, fill, kBorder, 1);
                text(r, label, fBtn_, kTextBody, DT_CENTER | DT_VCENTER);
            }
        };
        paintTab(rcTabSettings_, L"设置", page_ == 0, kHitTabSettings);
        paintTab(rcTabRecords_, WFormat(L"记录 · %zu", records_.size()), page_ == 1, kHitTabRecords);
        paintTab(rcTabAbout_, L"关于", page_ == 2, kHitTabAbout);
    }

    // ---- Shared bottom buttons ---------------------------------------------------
    auto paintGhost = [&]() {
        const bool hov = hover_ == kHitOpenData;
        const bool dn = pressed_ == kHitOpenData && pressInside_;
        const COLORREF fill = dn ? kSegHover : (hov ? kHairline : kCard);
        fillRound(rcOpenData_, Px(26), fill, hov ? RGB(148, 163, 184) : RGB(203, 213, 225), 1);
        text(rcOpenData_, L"打开数据文件夹", fBtn_, kTextBody, DT_CENTER | DT_VCENTER);
    };
    auto paintDone = [&]() {
        const bool hov = hover_ == kHitDone;
        const bool dn = pressed_ == kHitDone && pressInside_;
        const COLORREF fill = dn ? kAccentPressed : (hov ? kAccentHover : kAccent);
        fillRound(rcDone_, Px(26), fill, fill, 0);
        text(rcDone_, L"完成", fBtn_, RGB(255, 255, 255), DT_CENTER | DT_VCENTER);
    };

    auto drawRowText = [&](const RECT& row, int controlLeft, const std::wstring& mainText, const std::wstring& subText) {
        const int mainPx = touch_ ? 17 : 15;
        const int subPx = touch_ ? 13 : 12;
        const int mainH = Px(MulDiv(mainPx, 138, 100));
        const int subH = Px(MulDiv(subPx, 138, 100));
        const int total = mainH + Px(2) + subH;
        const int top = row.top + ((row.bottom - row.top) - total) / 2;
        const int x = row.left + cardPadH;
        const int right = controlLeft - Px(10);
        text(RECT{x, top, right, top + mainH}, mainText, fRow_, kTextDark, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
        text(RECT{x, top + mainH + Px(2), right, top + total}, subText, fSub_, kTextMuted, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    };

    auto paintSwitch = [&](const RECT& r, bool on, bool hovered, bool down) {
        COLORREF track;
        if (on) track = down ? kAccentPressed : (hovered ? kAccentHover : kAccent);
        else track = (hovered || down) ? kOffTrackHot : kOffTrack;
        fillRound(r, r.bottom - r.top, track, track, 0);
        const int pad = Px(touch_ ? 5 : 4);
        const int kd = (r.bottom - r.top) - pad * 2;
        const int kx = on ? r.right - pad - kd : r.left + pad;
        const int ky = r.top + pad;
        HBRUSH kb = CreateSolidBrush(RGB(255, 255, 255));
        HGDIOBJ ob = SelectObject(dc, kb);
        HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
        Ellipse(dc, kx, ky, kx + kd, ky + kd);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(kb);
    };

    auto paintSegTrack = [&](const RECT& track, const RECT* segs, const std::wstring* labels, int count, int firstId, int selected) {
        fillRound(track, track.bottom - track.top, kTrack, kTrack, 0);
        for (int i = 0; i < count; ++i) {
            const int id = firstId + i;
            const bool sel = i == selected;
            const bool hov = hover_ == id;
            const bool dn = pressed_ == id && pressInside_;
            const int d = segs[i].bottom - segs[i].top;
            if (sel) {
                const COLORREF fill = dn ? kAccentPressed : (hov ? kAccentHover : kAccent);
                fillRound(segs[i], d, fill, fill, 0);
                text(segs[i], labels[i], fBtn_, RGB(255, 255, 255), DT_CENTER | DT_VCENTER);
            } else if (hov || dn) {
                fillRound(segs[i], d, dn ? kSegDown : kSegHover, kSegHover, 0);
                text(segs[i], labels[i], fBtn_, kTextBody, DT_CENTER | DT_VCENTER);
            } else {
                text(segs[i], labels[i], fBtn_, RGB(71, 85, 105), DT_CENTER | DT_VCENTER);
            }
        }
    };

    if (page_ == 0) {
        // ---- Row hover / pressed backgrounds -----------------------------------
        auto rowHotBg = [&](const RECT& row, int id) {
            const bool hov = hover_ == id;
            const bool dn = pressed_ == id && pressInside_;
            if (!hov && !dn) return;
            RECT r{row.left + Px(6), row.top + Px(2), row.right - Px(6), row.bottom - Px(2)};
            fillRound(r, Px(22), dn ? kSegHover : kHairline, kBorder, 0);
        };
        rowHotBg(rcRowAutoStart_, kHitAutoStart);
        rowHotBg(rcRowSound_, kHitSound);

        hline(rcCardGeneral_.left + cardPadH, rcCardGeneral_.right - cardPadH, rcRowSound_.top, kHairline);
        hline(rcCardPrompt_.left + cardPadH, rcCardPrompt_.right - cardPadH, rcRowTimeout_.top, kHairline);

        // ---- Card 1 rows ---------------------------------------------------------
        const Settings& s = *ctx_.settings;
        drawRowText(rcRowAutoStart_, rcSwitchAuto_.left, L"开机自动启动", L"登录 Windows 后自动在后台运行");
        paintSwitch(rcSwitchAuto_, autostart_, hover_ == kHitAutoStart, pressed_ == kHitAutoStart && pressInside_);

        drawRowText(rcRowSound_, rcSwitchSound_.left, L"提示音", L"弹出续播提示时播放提示音");
        paintSwitch(rcSwitchSound_, s.sound, hover_ == kHitSound, pressed_ == kHitSound && pressInside_);

        // ---- Card 2 rows ---------------------------------------------------------
        const std::wstring touchLabels[3] = {L"自动", L"开启", L"关闭"};
        const int touchSel = (s.touchMode >= 0 && s.touchMode <= 2) ? s.touchMode : 0;
        drawRowText(rcRowTouch_, rcTouchTrack_.left, L"触控优化", L"自动：检测到触摸屏时启用大按钮布局");
        paintSegTrack(rcTouchTrack_, rcTouchSeg_, touchLabels, 3, kHitTouchAuto, touchSel);

        const std::wstring timeLabels[4] = {L"10 秒", L"20 秒", L"30 秒", L"不收起"};
        const int kValues[4] = {10, 20, 30, 0};
        int timeSel = -1;
        for (int i = 0; i < 4; ++i) {
            if (kValues[i] == s.timeoutSeconds) timeSel = i;
        }
        drawRowText(rcRowTimeout_, rcTimeTrack_.left, L"提示自动收起", L"超时只收起提醒，不翻页不改记录");
        paintSegTrack(rcTimeTrack_, rcTimeSeg_, timeLabels, 4, kHitTime10, timeSel);

        // ---- Compatibility card ---------------------------------------------------
        {
            const int top = rcCompat_.top + Px(9);
            const int lineH = Px(touch_ ? 20 : 19);
            RECT l1{rcCompat_.left + cardPadH, top, rcCompat_.right - cardPadH, top + lineH};
            RECT l2{l1.left, top + lineH + Px(1), l1.right, top + lineH + Px(1) + lineH};
            text(l1, compatLine1_, fSmallBold_, kTextBody, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
            text(l2, compatLine2_, fSmall_, kTextMuted, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
        }
    } else if (page_ == 2) {
        // ---- About page: clickable author card -------------------------------------
        {
            const bool aHov = hover_ == kHitAuthor;
            const bool aDn = pressed_ == kHitAuthor && pressInside_;
            if (aHov || aDn) {
                RECT bg{rcRowAuthor_.left + Px(6), rcRowAuthor_.top + Px(2), rcRowAuthor_.right - Px(6),
                        rcRowAuthor_.bottom - Px(2)};
                fillRound(bg, Px(22), aDn ? kSegHover : kHairline, kBorder, 0);
            }
            const int rowL = rcRowAuthor_.left + cardPadH;
            const int rowR = rcRowAuthor_.right - cardPadH;
            const int labH = Px(touch_ ? 18 : 16);
            const int nameH = Px(touch_ ? 32 : 30);
            const int subH = Px(touch_ ? 19 : 17);
            const int total = labH + Px(2) + nameH + Px(2) + subH;
            const int top = rcRowAuthor_.top + ((rcRowAuthor_.bottom - rcRowAuthor_.top) - total) / 2;

            // "打开主页" pill on the right of the name line (same hit area as the row).
            const int pillH = Px(m_.smallBtnH);
            const int pillW = TextWidth(dc, kAuthorOpenLabel, fBtn_) + Px(16) * 2;
            const int nameTop = top + labH + Px(2);
            RECT pill{rowR - pillW, nameTop + (nameH - pillH) / 2, rowR, nameTop + (nameH - pillH) / 2 + pillH};
            const int nameRight = pill.left - Px(10);

            text(RECT{rowL, top, rowR, top + labH}, L"制作者", fSub_, kTextMuted, DT_LEFT | DT_VCENTER);
            text(RECT{rowL, nameTop, nameRight, nameTop + nameH}, kAuthorName, fTitle_, (aHov || aDn) ? kAccentHover : kAccent,
                 DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
            text(RECT{rowL, nameTop + nameH + Px(2), rowR, top + total}, WFormat(L"%s · %s", kAuthorAccount, kAuthorUrl), fSub_,
                 kTextMuted, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);

            const COLORREF pillFill = (aHov || aDn) ? (aDn ? kAccentPressed : kAccentHover) : kBg;
            fillRound(pill, pillH, pillFill, (aHov || aDn) ? pillFill : kBorder, 1);
            text(pill, kAuthorOpenLabel, fBtn_, (aHov || aDn) ? RGB(255, 255, 255) : kAccent, DT_CENTER | DT_VCENTER);
        }

        // ---- App info card -----------------------------------------------------------
        {
            hline(rcCardAbout_.left + cardPadH, rcCardAbout_.right - cardPadH, rcRowAppHelp_.top, kHairline);
            const int fullRight = rcCardAbout_.right - cardPadH + Px(10);
            drawRowText(rcRowAppName_, fullRight, L"演示续播助手",
                        WFormat(L"版本 %s · 关闭演示文稿时记住页码，下次打开时询问是否续播", kAppVersion));
            drawRowText(rcRowAppHelp_, fullRight, L"支持与隐私",
                        L"记录只保存在本机，不联网 · 支持 WPS 演示 12.1 与 Microsoft PowerPoint");
        }
        text(rcAboutFooter_, L"单击制作者名称或“打开主页”，即可在浏览器中访问其哔哩哔哩空间", fSmall_, kTextFaint,
             DT_CENTER | DT_VCENTER);
    } else {
        // ---- Records page -----------------------------------------------------------
        RECT rTitle{rcRecordsHeader_.left, rcRecordsHeader_.top, rcRecordsHeader_.right, rcRecordsHeader_.bottom};
        text(rTitle, L"已记录的文稿", fSection_, kTextDark, DT_LEFT | DT_VCENTER);
        const int titleW = TextWidth(dc, L"已记录的文稿", fSection_);
        text(RECT{rcRecordsHeader_.left + titleW + Px(10), rTitle.top, rTitle.right, rTitle.bottom},
             WFormat(L"共 %d 篇", static_cast<int>(records_.size())), fSub_, kTextMuted, DT_LEFT | DT_VCENTER);

        {
            const bool canClear = !records_.empty();
            const bool confirming = canClear && clearConfirmUntil_ != 0;
            const bool hov = canClear && hover_ == kHitClearAll;
            const bool dn = canClear && pressed_ == kHitClearAll && pressInside_;
            if (confirming) {
                fillRound(rcClearAll_, Px(24), dn ? kRedPressed : (hov ? kRedHover : kRed), kRed, 0);
                text(rcClearAll_, L"再点一次确认清空", fBtn_, RGB(255, 255, 255), DT_CENTER | DT_VCENTER);
            } else if (canClear) {
                if (hov || dn) fillRound(rcClearAll_, Px(24), dn ? kRedSoftDown : kRedSoft, kRedSoft, 0);
                text(rcClearAll_, L"清空全部", fBtn_, kRed, DT_CENTER | DT_VCENTER);
            } else {
                text(rcClearAll_, L"清空全部", fBtn_, kTextDisabled, DT_CENTER | DT_VCENTER);
            }
        }

        const int rowsTop = rcRecRows_[0].top;
        const int rowsBottom = rcRecRows_[kRowsPerPage - 1].bottom;
        if (records_.empty()) {
            const int mid = (rowsTop + rowsBottom) / 2;
            text(RECT{rcCardRecords_.left + cardPadH, mid - Px(30), rcCardRecords_.right - cardPadH, mid - Px(4)}, L"还没有记录", fSection_,
                 kTextBody, DT_CENTER | DT_VCENTER);
            text(RECT{rcCardRecords_.left + cardPadH, mid + Px(2), rcCardRecords_.right - cardPadH, mid + Px(26)},
                 L"关闭演示文稿后，上次停留的页码会自动记在这里", fSub_, kTextMuted, DT_CENTER | DT_VCENTER);
        } else {
            const int startIdx = recPage_ * kRowsPerPage;
            for (int i = 0; i < kRowsPerPage; ++i) {
                const int idx = startIdx + i;
                if (idx >= static_cast<int>(records_.size())) break;
                const DocRecord& rec = records_[static_cast<size_t>(idx)];
                fillRound(rcRecRows_[i], Px(24), kBg, kRowBorder, 1);
                const int delId = kHitDelete0 + i;
                const bool dHov = hover_ == delId;
                const bool dDn = pressed_ == delId && pressInside_;

                // text block
                const int mainH = Px(MulDiv(touch_ ? 17 : 15, 138, 100));
                const int subH = Px(MulDiv(touch_ ? 13 : 12, 138, 100));
                const int total = mainH + Px(2) + subH;
                const int top = rcRecRows_[i].top + ((rcRecRows_[i].bottom - rcRecRows_[i].top) - total) / 2;
                const int tx = rcRecRows_[i].left + Px(14);
                const int tr = rcDelete_[i].left - Px(10);
                text(RECT{tx, top, tr, top + mainH}, FileNameOf(rec.path), fRow_, kTextDark, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
                std::wstring sub;
                if (rec.total > 0) sub = WFormat(L"第 %d / %d 页  ·  %s", rec.page, rec.total, FormatRelativeTime(rec.updated).c_str());
                else sub = WFormat(L"第 %d 页  ·  %s", rec.page, FormatRelativeTime(rec.updated).c_str());
                text(RECT{tx, top + mainH + Px(2), tr, top + total}, sub, fSub_, kTextMuted, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);

                // delete button
                const COLORREF fill = dDn ? kRedSoftDown : (dHov ? kRedSoft : kCard);
                fillRound(rcDelete_[i], Px(22), fill, dHov ? kRedBorderHot : kRedBorder, 1);
                text(rcDelete_[i], L"删除", fBtn_, kRed, DT_CENTER | DT_VCENTER);
            }
        }

        // pager
        if (!records_.empty()) {
            const int total = TotalRecordPages();
            auto paintPagerBtn = [&](const RECT& r, const std::wstring& label, int id, bool enabled) {
                const bool hov = enabled && hover_ == id;
                const bool dn = enabled && pressed_ == id && pressInside_;
                const COLORREF fill = !enabled ? kBg : (dn ? kSegHover : (hov ? kHairline : kCard));
                const COLORREF border = !enabled ? kBorder : (hov ? RGB(148, 163, 184) : RGB(203, 213, 225));
                fillRound(r, Px(22), fill, border, 1);
                text(r, label, fBtn_, enabled ? kTextBody : kTextDisabled, DT_CENTER | DT_VCENTER);
            };
            paintPagerBtn(rcPrev_, L"上一页", kHitPrev, recPage_ > 0);
            paintPagerBtn(rcNext_, L"下一页", kHitNext, recPage_ + 1 < total);
            text(RECT{rcPager_.left + (rcNext_.right - rcPager_.left) + Px(4), rcPager_.top, rcPager_.right, rcPager_.bottom},
                 WFormat(L"第 %d / %d 页", recPage_ + 1, total), fSub_, kTextMuted, DT_RIGHT | DT_VCENTER);
        }
    }

    paintGhost();
    paintDone();

    // ---- Window hairline border (drawn last so it stays crisp) ---------------------
    {
        HPEN pen = CreatePen(PS_SOLID, 1, kBorder);
        HGDIOBJ op = SelectObject(dc, pen);
        HGDIOBJ ob = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        const int d = Px(touch_ ? 40 : 36);
        RoundRect(dc, 0, 0, W_, H_, d, d);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(pen);
    }
}
