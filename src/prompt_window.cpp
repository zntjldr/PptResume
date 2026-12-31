// prompt_window.cpp
#include "prompt_window.h"

#include "app_icon.h"
#include "pointer_util.h"
#include "util.h"

#include <algorithm>
#include <cstdint>

#ifndef FW_SEMIBOLD
#define FW_SEMIBOLD 600
#endif

namespace {

// GUID-based class name keeps us clear of any other tray helper or classroom tool.
constexpr wchar_t kClassName[] = L"PptResume.Prompt.{B2D4E6F8-1A3C-4E5F-9B7D-8C0A2E4F6B13}";

constexpr COLORREF kBg = RGB(255, 255, 255);
constexpr COLORREF kBorder = RGB(226, 232, 240);
constexpr COLORREF kTextTitle = RGB(17, 24, 39);
constexpr COLORREF kTextMuted = RGB(100, 116, 139);
constexpr COLORREF kTextBody = RGB(71, 85, 105);
constexpr COLORREF kAccent = RGB(37, 99, 235);
constexpr COLORREF kAccentHover = RGB(29, 78, 216);
constexpr COLORREF kAccentPressed = RGB(30, 64, 175);
constexpr COLORREF kSecondaryBorder = RGB(203, 213, 225);
constexpr COLORREF kSecondaryBorderHover = RGB(148, 163, 184);
constexpr COLORREF kSecondaryHover = RGB(241, 245, 249);
constexpr COLORREF kSecondaryPressed = RGB(226, 232, 240);
constexpr COLORREF kSecondaryText = RGB(51, 65, 85);
constexpr COLORREF kCountText = RGB(148, 163, 184);
constexpr COLORREF kProgressTrack = RGB(232, 238, 251);
constexpr COLORREF kProgressFill = RGB(59, 130, 246);

}  // namespace

PromptWindow::~PromptWindow() {
    onDecide_ = nullptr;
    if (hwnd_) {
        HWND h = hwnd_;
        DestroyWindow(h);
        hwnd_ = nullptr;
    }
}

int PromptWindow::Px(int dip) const {
    return MulDiv(dip, dpi_, 96);
}

int PromptWindow::TextWidth(HDC hdc, const std::wstring& text, HFONT font) const {
    if (!hdc || !font || text.empty()) return 0;
    HGDIOBJ old = SelectObject(hdc, font);
    SIZE sz{};
    GetTextExtentPoint32W(hdc, text.c_str(), static_cast<int>(text.size()), &sz);
    SelectObject(hdc, old);
    return sz.cx;
}

LRESULT CALLBACK PromptWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<PromptWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
    }
    auto* self = reinterpret_cast<PromptWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->Handle(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void PromptWindow::CancelPress() {
    if (pressed_ == 0 && activePointer_ == 0) return;
    pressed_ = 0;
    activePointer_ = 0;
    pressInside_ = true;
    if (hwnd_) {
        if (GetCapture() == hwnd_) ReleaseCapture();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

LRESULT PromptWindow::Handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            return OnCreate() ? 0 : -1;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_POINTERACTIVATE:
            return PA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            OnPaint();
            return 0;
        case WM_TIMER:
            if (wParam == kTimerId) {
                OnTick();
                return 0;
            }
            break;
        // ---- Pointer input (mouse, touch, pen all arrive here) ----------------
        case WM_POINTERDOWN: {
            if (activePointer_ != 0) return 0;  // ignore extra fingers
            UINT32 id = PointerIdFromWParam(wParam);
            POINT pt{};
            if (!PointerClientPos(hwnd, id, pt)) return 0;
            int h = HitTest(pt.x, pt.y);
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
            UINT32 id = PointerIdFromWParam(wParam);
            POINT pt{};
            if (!PointerClientPos(hwnd, id, pt)) return 0;
            if (activePointer_ == id) {
                // Finger slid off the button? Drop the pressed look, but keep the
                // gesture alive within the touch slop so a slightly sloppy tap still counts.
                int slop = pointerTouch_ ? Px(18) : 0;
                bool inside = IsWithin(pressed_, pt, slop);
                if (inside != pressInside_) {
                    pressInside_ = inside;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            } else if (activePointer_ == 0 && !PointerIsTouch(id)) {
                int h = HitTest(pt.x, pt.y);
                if (h != hover_) {
                    hover_ = h;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_POINTERUP: {
            UINT32 id = PointerIdFromWParam(wParam);
            if (activePointer_ != id || pressed_ == 0) return 0;
            POINT pt{};
            bool have = PointerClientPos(hwnd, id, pt);
            int was = pressed_;
            int slop = pointerTouch_ ? Px(18) : 0;
            int cur = have ? HitTest(pt.x, pt.y) : 0;
            bool fire = have && (cur == was || (cur == 0 && IsWithin(was, pt, slop)));
            pressed_ = 0;
            activePointer_ = 0;
            pressInside_ = true;
            if (GetCapture() == hwnd) ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            if (fire) Finish(was == 1 ? PromptResult::JumpBack : PromptResult::StartOver);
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
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                SetCursor(LoadCursorW(nullptr, HitTest(pt.x, pt.y) != 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_CLOSE:
            Finish(PromptResult::AutoSkip);
            return 0;
        case WM_DESTROY:
            OnDestroy();
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool PromptWindow::Show(HINSTANCE hInst, const PromptInfo& info, DecideFn onDecide) {
    if (hwnd_) Dismiss();
    hInst_ = hInst;
    info_ = info;
    onDecide_ = std::move(onDecide);
    done_ = false;
    hover_ = 0;
    pressed_ = 0;
    activePointer_ = 0;
    pressInside_ = true;
    touch_ = info_.touchLayout;

    title_ = L"继续上次的进度？";
    primaryLabel_ = WFormat(L"回到第 %d 页", info_.page);
    secondaryLabel_ = L"从头开始";

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
        wc.lpfnWndProc = &PromptWindow::StaticWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = CreateSlideAppIcon(64);
        wc.hIconSm = CreateSlideAppIcon(20);
        wc.lpszClassName = kClassName;
        if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            onDecide_ = nullptr;
            return false;
        }
        registered = true;
    }

    // Work out the target monitor first: the card is created directly on it so
    // WM_CREATE sees that monitor's DPI (important when the screens use
    // different scaling factors).
    POINT cursor;
    GetCursorPos(&cursor);
    HMONITOR mon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) work = mi.rcWork;

    // WS_EX_NOACTIVATE: never steals foreground focus from WPS / PowerPoint or
    // any classroom software; the card still sits on top and accepts taps.
    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClassName, L"演示续播助手", WS_POPUP, work.left, work.top, 10,
                            10, nullptr, nullptr, hInst, this);
    if (!hwnd_) {
        onDecide_ = nullptr;
        return false;
    }

    int workW = work.right - work.left;
    int workH = work.bottom - work.top;
    int x = work.left + (workW - W_) / 2;
    // Touch cards sit a little higher so a hand reaching from below never covers them.
    int pct = touch_ ? 30 : 42;
    int y = work.top + static_cast<int>((static_cast<long long>(workH) - H_) * pct / 100);
    if (y < work.top) y = work.top;
    if (x < work.left) x = work.left;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, W_, H_, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void PromptWindow::Dismiss() {
    onDecide_ = nullptr;
    done_ = true;
    HWND h = hwnd_;
    if (h) {
        KillTimer(h, kTimerId);
        DestroyWindow(h);
    }
    hwnd_ = nullptr;
}

void PromptWindow::Finish(PromptResult result) {
    if (done_) return;
    done_ = true;
    DecideFn cb = std::move(onDecide_);
    onDecide_ = nullptr;
    HWND h = hwnd_;
    if (h) {
        KillTimer(h, kTimerId);
        DestroyWindow(h);
    }
    hwnd_ = nullptr;
    if (cb) cb(result);
}

bool PromptWindow::OnCreate() {
    dpi_ = 96;
    UINT d = GetDpiForWindow(hwnd_);
    if (d >= 72 && d <= 480) dpi_ = static_cast<int>(d);

    W_ = Px(touch_ ? 564 : 452);
    H_ = Px(touch_ ? 224 : 186);

    auto makeFont = [&](int px, int weight) -> HFONT {
        return CreateFontW(-MulDiv(px, dpi_, 96), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    };
    if (touch_) {
        fTitle_ = makeFont(22, FW_SEMIBOLD);
        fSub_ = makeFont(15, FW_NORMAL);
        fBody_ = makeFont(16, FW_NORMAL);
        fNum_ = makeFont(19, FW_SEMIBOLD);
        fBtn_ = makeFont(17, FW_SEMIBOLD);
        fSmall_ = makeFont(13, FW_NORMAL);
    } else {
        fTitle_ = makeFont(17, FW_SEMIBOLD);
        fSub_ = makeFont(13, FW_NORMAL);
        fBody_ = makeFont(14, FW_NORMAL);
        fNum_ = makeFont(15, FW_SEMIBOLD);
        fBtn_ = makeFont(14, FW_SEMIBOLD);
        fSmall_ = makeFont(12, FW_NORMAL);
    }

    HDC hdc = GetDC(hwnd_);
    Layout(hdc);
    ReleaseDC(hwnd_, hdc);

    // Rounded window region (ellipse diameter = 2 x corner radius).
    int radius = Px(touch_ ? 38 : 28);
    HRGN rgn = CreateRoundRectRgn(0, 0, W_ + 1, H_ + 1, radius, radius);
    if (rgn && !SetWindowRgn(hwnd_, rgn, FALSE)) DeleteObject(rgn);

    infinite_ = info_.timeoutSeconds <= 0;
    totalMs_ = infinite_ ? 0 : info_.timeoutSeconds * 1000;
    remainingMs_ = totalMs_;
    lastTick_ = GetTickCount64();
    if (!infinite_) SetTimer(hwnd_, kTimerId, 100, nullptr);
    return true;
}

void PromptWindow::OnDestroy() {
    if (hwnd_) KillTimer(hwnd_, kTimerId);
    auto del = [](HFONT& f) {
        if (f) {
            DeleteObject(f);
            f = nullptr;
        }
    };
    del(fTitle_);
    del(fSub_);
    del(fBody_);
    del(fNum_);
    del(fBtn_);
    del(fSmall_);
    hwnd_ = nullptr;
    hover_ = 0;
    pressed_ = 0;
    activePointer_ = 0;
}

void PromptWindow::Layout(HDC hdc) {
    if (touch_) {
        const int pad = Px(26);
        const int icon = Px(58);
        const int gap = Px(18);
        iconRect_ = {pad, Px(22), pad + icon, Px(22) + icon};
        textX_ = iconRect_.right + gap;
        titleRect_ = {textX_, Px(20), W_ - pad, Px(20) + Px(34)};
        fileRect_ = {textX_, Px(57), W_ - pad, Px(57) + Px(24)};
        infoCenterY_ = Px(108);

        const int btnTop = Px(138);
        const int btnH = Px(62);
        int pw = std::max(TextWidth(hdc, primaryLabel_, fBtn_) + Px(28) * 2, Px(182));
        int sw = std::max(TextWidth(hdc, secondaryLabel_, fBtn_) + Px(26) * 2, Px(152));
        rcPrimary_ = {W_ - pad - pw, btnTop, W_ - pad, btnTop + btnH};
        rcSecondary_ = {rcPrimary_.left - Px(14) - sw, btnTop, rcPrimary_.left - Px(14), btnTop + btnH};
        rcCountdown_ = {pad, btnTop, rcSecondary_.left - Px(10), btnTop + btnH};
    } else {
        const int pad = Px(22);
        const int icon = Px(46);
        const int gap = Px(16);
        iconRect_ = {pad, Px(20), pad + icon, Px(20) + icon};
        textX_ = iconRect_.right + gap;
        titleRect_ = {textX_, Px(15), W_ - pad, Px(15) + Px(26)};
        fileRect_ = {textX_, Px(43), W_ - pad, Px(43) + Px(20)};
        infoCenterY_ = Px(86) + Px(11);

        const int btnTop = Px(124);
        const int btnH = Px(38);
        int pw = TextWidth(hdc, primaryLabel_, fBtn_) + Px(20) * 2;
        int sw = TextWidth(hdc, secondaryLabel_, fBtn_) + Px(18) * 2;
        rcPrimary_ = {W_ - pad - pw, btnTop, W_ - pad, btnTop + btnH};
        rcSecondary_ = {rcPrimary_.left - Px(10) - sw, btnTop, rcPrimary_.left - Px(10), btnTop + btnH};
        rcCountdown_ = {pad, btnTop, rcSecondary_.left - Px(8), btnTop + btnH};
    }
}

int PromptWindow::HitTest(int x, int y) const {
    POINT pt{x, y};
    if (PtInRect(&rcPrimary_, pt)) return 1;
    if (PtInRect(&rcSecondary_, pt)) return 2;
    return 0;
}

bool PromptWindow::IsWithin(int hit, POINT pt, int slop) const {
    const RECT* rc = hit == 1 ? &rcPrimary_ : (hit == 2 ? &rcSecondary_ : nullptr);
    if (!rc) return false;
    return pt.x >= rc->left - slop && pt.x <= rc->right + slop && pt.y >= rc->top - slop && pt.y <= rc->bottom + slop;
}

void PromptWindow::OnTick() {
    if (infinite_) return;
    ULONGLONG now = GetTickCount64();
    ULONGLONG dt = now - lastTick_;
    lastTick_ = now;
    if (dt > 2000) dt = 2000;
    if (remainingMs_ > 0) {
        remainingMs_ -= static_cast<int>(dt);
        if (remainingMs_ <= 0) {
            remainingMs_ = 0;
            Finish(PromptResult::AutoSkip);
            return;
        }
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void PromptWindow::OnPaint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd_, &ps);
    RECT rc;
    GetClientRect(hwnd_, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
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

void PromptWindow::Paint(HDC dc) {
    SetBkMode(dc, TRANSPARENT);

    RECT all{0, 0, W_, H_};
    HBRUSH bg = CreateSolidBrush(kBg);
    FillRect(dc, &all, bg);
    DeleteObject(bg);

    // ---- Icon tile --------------------------------------------------------
    {
        const int il = iconRect_.left;
        const int it = iconRect_.top;
        const int iw = iconRect_.right - il;
        const int ih = iconRect_.bottom - it;
        auto I = [&](int dip) { return MulDiv(dip, iw, 46); };

        HRGN rgn = CreateRoundRectRgn(il, it, il + iw + 1, it + ih + 1, I(24), I(24));
        int saved = SaveDC(dc);
        SelectClipRgn(dc, rgn);
        TRIVERTEX v[2];
        v[0].x = il;
        v[0].y = it;
        v[0].Red = 0x3B00;
        v[0].Green = 0x8200;
        v[0].Blue = 0xF600;
        v[0].Alpha = 0;
        v[1].x = il + iw;
        v[1].y = it + ih;
        v[1].Red = 0x1D00;
        v[1].Green = 0x4E00;
        v[1].Blue = 0xD800;
        v[1].Alpha = 0;
        GRADIENT_RECT gr{0, 1};
        GradientFill(dc, v, 2, &gr, 1, GRADIENT_FILL_RECT_V);
        RestoreDC(dc, saved);
        DeleteObject(rgn);

        HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
        HGDIOBJ oldBr = SelectObject(dc, white);
        HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        int sx = il + I(9);
        int sy = it + I(11);
        int sw = I(28);
        int sh = I(17);
        RoundRect(dc, sx, sy, sx + sw, sy + sh, I(7), I(7));
        HBRUSH triBr = CreateSolidBrush(RGB(29, 78, 216));
        SelectObject(dc, triBr);
        POINT tri[3] = {{il + I(19), it + I(15)}, {il + I(28), it + I(20)}, {il + I(19), it + I(25)}};
        Polygon(dc, tri, 3);
        SelectObject(dc, oldBr);
        SelectObject(dc, oldPen);
        DeleteObject(triBr);
        DeleteObject(white);
    }

    // ---- Title + file name -------------------------------------------------
    {
        HGDIOBJ oldFont = SelectObject(dc, fTitle_);
        SetTextColor(dc, kTextTitle);
        RECT rt = titleRect_;
        DrawTextW(dc, title_.c_str(), -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        SelectObject(dc, fSub_);
        SetTextColor(dc, kTextMuted);
        RECT rf = fileRect_;
        DrawTextW(dc, info_.fileName.c_str(), -1, &rf, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, oldFont);
    }

    // ---- "Last viewed page N of M" line -------------------------------------
    {
        auto drawPiece = [&](const std::wstring& text, HFONT font, COLORREF color, int x, int cy) -> int {
            HGDIOBJ old = SelectObject(dc, font);
            SetTextColor(dc, color);
            SIZE sz{};
            GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &sz);
            TextOutW(dc, x, cy - sz.cy / 2, text.c_str(), static_cast<int>(text.size()));
            SelectObject(dc, old);
            return sz.cx;
        };
        int cy = infoCenterY_;
        int x = touch_ ? Px(26) : Px(22);
        x += drawPiece(L"上次看到第 ", fBody_, kTextBody, x, cy);
        x += drawPiece(std::to_wstring(info_.page), fNum_, kAccent, x, cy);
        x += drawPiece(L" 页", fBody_, kTextBody, x, cy);
        if (info_.total > 0) drawPiece(WFormat(L"  ·  共 %d 页", info_.total), fBody_, kTextBody, x, cy);
    }

    // ---- Buttons -------------------------------------------------------------
    {
        auto paintButton = [&](const RECT& rc, const std::wstring& label, bool primary, bool hovered, bool down) {
            COLORREF fill, border, txt;
            if (primary) {
                fill = down ? kAccentPressed : (hovered ? kAccentHover : kAccent);
                border = fill;
                txt = RGB(255, 255, 255);
            } else {
                fill = down ? kSecondaryPressed : (hovered ? kSecondaryHover : RGB(255, 255, 255));
                border = down ? kSecondaryBorderHover : (hovered ? kSecondaryBorderHover : kSecondaryBorder);
                txt = kSecondaryText;
            }
            HBRUSH br = CreateSolidBrush(fill);
            HPEN pen = CreatePen(PS_SOLID, std::max(1, Px(touch_ ? 2 : 1)), border);
            HGDIOBJ oldBr = SelectObject(dc, br);
            HGDIOBJ oldPen = SelectObject(dc, pen);
            int r = Px(touch_ ? 44 : 16);
            RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, r, r);
            SelectObject(dc, oldBr);
            SelectObject(dc, oldPen);
            DeleteObject(br);
            DeleteObject(pen);

            HGDIOBJ oldF = SelectObject(dc, fBtn_);
            SetTextColor(dc, txt);
            RECT rt = rc;
            DrawTextW(dc, label.c_str(), -1, &rt, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, oldF);
        };
        paintButton(rcSecondary_, secondaryLabel_, false, hover_ == 2, pressed_ == 2 && pressInside_);
        paintButton(rcPrimary_, primaryLabel_, true, hover_ == 1, pressed_ == 1 && pressInside_);
    }

    // ---- Countdown text ------------------------------------------------------
    {
        std::wstring cnt;
        if (infinite_) {
            cnt = L"不会自动收起";
        } else {
            int secs = (remainingMs_ + 999) / 1000;
            cnt = WFormat(L"%d 秒后自动收起", secs);
        }
        HGDIOBJ oldF = SelectObject(dc, fSmall_);
        SetTextColor(dc, kCountText);
        RECT rc = rcCountdown_;
        DrawTextW(dc, cnt.c_str(), -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, oldF);
    }

    // ---- Countdown progress bar along the bottom edge ------------------------
    if (!infinite_) {
        int barH = std::max(Px(touch_ ? 4 : 3), 2);
        RECT track{0, H_ - barH, W_, H_};
        HBRUSH tb = CreateSolidBrush(kProgressTrack);
        FillRect(dc, &track, tb);
        DeleteObject(tb);
        int w = static_cast<int>(static_cast<long long>(W_) * remainingMs_ / (totalMs_ > 0 ? totalMs_ : 1));
        if (w > 0) {
            RECT fill{0, H_ - barH, w, H_};
            HBRUSH fb = CreateSolidBrush(kProgressFill);
            FillRect(dc, &fill, fb);
            DeleteObject(fb);
        }
    }

    // ---- Hairline border -----------------------------------------------------
    {
        HPEN pen = CreatePen(PS_SOLID, 1, kBorder);
        HGDIOBJ oldPen = SelectObject(dc, pen);
        HGDIOBJ oldBr = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        int r = Px(touch_ ? 38 : 28);
        RoundRect(dc, 0, 0, W_, H_, r, r);
        SelectObject(dc, oldBr);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    }
}
