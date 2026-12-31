// tray.cpp
#include "tray.h"

#include <cwchar>

bool TrayIcon::Add(HWND hwnd, UINT callbackMsg, HICON icon, const std::wstring& tip) {
    if (added_) Remove();
    nid_ = {};
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid_.uCallbackMessage = callbackMsg;
    nid_.hIcon = icon;
    wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);
    tip_ = tip;
    added_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    return added_;
}

void TrayIcon::Remove() {
    if (!added_) return;
    Shell_NotifyIconW(NIM_DELETE, &nid_);
    added_ = false;
}

void TrayIcon::UpdateTip(const std::wstring& tip) {
    if (!added_) return;
    // Shell_NotifyIcon(NIM_MODIFY) makes the taskbar notification area repaint
    // its icons; only talk to the shell when the text really changed.
    if (tip == tip_) return;
    tip_ = tip;
    nid_.uFlags = NIF_TIP | NIF_SHOWTIP;
    wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void TrayIcon::ShowBalloon(const std::wstring& title, const std::wstring& text, DWORD flags) {
    if (!added_) return;
    nid_.uFlags = NIF_INFO;
    nid_.dwInfoFlags = flags;
    nid_.uTimeout = 6000;
    wcsncpy_s(nid_.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid_.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
    // Restore regular flags for future calls.
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
}
