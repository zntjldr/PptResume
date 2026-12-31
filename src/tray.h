// tray.h — taskbar notification-area icon wrapper.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <shellapi.h>

#include <string>

class TrayIcon {
public:
    bool Add(HWND hwnd, UINT callbackMsg, HICON icon, const std::wstring& tip);
    void Remove();
    void UpdateTip(const std::wstring& tip);
    void ShowBalloon(const std::wstring& title, const std::wstring& text, DWORD flags = NIIF_INFO);

private:
    NOTIFYICONDATAW nid_{};
    bool added_ = false;
    std::wstring tip_;  // last tip handed to the shell (avoids redundant NIM_MODIFY)
};
