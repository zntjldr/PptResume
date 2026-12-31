// autostart.cpp
#include "autostart.h"

#include <windows.h>

#include "util.h"

namespace {

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kValueName[] = L"PptResume";
constexpr wchar_t kAppKey[] = L"Software\\PptResume";
constexpr wchar_t kWelcomeValue[] = L"Welcomed";

}  // namespace

bool IsAutoStartEnabled() {
    wchar_t buf[1024] = {};
    DWORD cb = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kValueName, RRF_RT_REG_SZ, nullptr, buf, &cb) != ERROR_SUCCESS) return false;
    std::wstring cmd = buf;
    std::wstring exe = GetModulePath();
    std::wstring quoted = L"\"" + exe + L"\"";
    return _wcsicmp(cmd.c_str(), quoted.c_str()) == 0 || _wcsicmp(cmd.c_str(), exe.c_str()) == 0;
}

bool SetAutoStartEnabled(bool enable) {
    if (enable) {
        std::wstring exe = GetModulePath();
        std::wstring cmd = L"\"" + exe + L"\"";
        LONG r = RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kValueName, REG_SZ, cmd.c_str(),
                                 static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
        return r == ERROR_SUCCESS;
    }
    LONG r = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kValueName);
    return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
}

bool TakeFirstRunFlag() {
    DWORD v = 0;
    DWORD cb = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, kAppKey, kWelcomeValue, RRF_RT_REG_DWORD, nullptr, &v, &cb) == ERROR_SUCCESS && v != 0) {
        return false;
    }
    v = 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, kAppKey, kWelcomeValue, REG_DWORD, &v, sizeof(v));
    return true;
}
