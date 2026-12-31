// util.cpp
#include "util.h"

#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cwchar>
#include <vector>

namespace {

std::wstring NumToStr(unsigned long long v, int base, int width, wchar_t pad) {
    const wchar_t* digits = L"0123456789ABCDEF";
    std::wstring s;
    if (v == 0) s = L"0";
    while (v) {
        s.push_back(digits[v % base]);
        v /= base;
    }
    while (static_cast<int>(s.size()) < width) s.push_back(pad);
    std::reverse(s.begin(), s.end());
    return s;
}

std::wstring FormatV(const wchar_t* fmt, va_list ap) {
    std::wstring r;
    const wchar_t* p = fmt;
    while (*p) {
        if (*p != L'%') {
            r.push_back(*p++);
            continue;
        }
        ++p;
        if (*p == L'%') {
            r.push_back(L'%');
            ++p;
            continue;
        }
        int width = 0;
        bool zeroPad = false;
        bool leftAlign = false;
        while (*p == L'0' || *p == L'-' || *p == L'+' || *p == L' ' || *p == L'#') {
            if (*p == L'0') zeroPad = true;
            if (*p == L'-') leftAlign = true;
            ++p;
        }
        while (*p >= L'0' && *p <= L'9') {
            width = width * 10 + (*p - L'0');
            ++p;
        }
        int lenMod = 0;  // 0 int, 1 long, 2 long long, 3 size_t
        if (*p == L'l') {
            ++p;
            lenMod = 1;
            if (*p == L'l') {
                ++p;
                lenMod = 2;
            }
        } else if (*p == L'z') {
            ++p;
            lenMod = 3;
        } else if (*p == L'h') {
            ++p;
        }
        wchar_t conv = *p ? *p++ : 0;
        wchar_t pad = (zeroPad && !leftAlign) ? L'0' : L' ';
        switch (conv) {
            case L's': {
                const wchar_t* s = va_arg(ap, const wchar_t*);
                r += s ? s : L"(null)";
                break;
            }
            case L'd':
            case L'i': {
                long long v;
                if (lenMod == 1)
                    v = va_arg(ap, long);
                else if (lenMod == 2)
                    v = va_arg(ap, long long);
                else if (lenMod == 3)
                    v = static_cast<long long>(va_arg(ap, ptrdiff_t));
                else
                    v = va_arg(ap, int);
                bool neg = v < 0;
                unsigned long long uv = neg ? static_cast<unsigned long long>(-(v + 1)) + 1 : static_cast<unsigned long long>(v);
                std::wstring digits = NumToStr(uv, 10, width - (neg ? 1 : 0), pad);
                if (neg) digits.insert(digits.begin(), L'-');
                r += digits;
                break;
            }
            case L'u':
            case L'x':
            case L'X': {
                unsigned long long v;
                if (lenMod == 1)
                    v = va_arg(ap, unsigned long);
                else if (lenMod == 2)
                    v = va_arg(ap, unsigned long long);
                else if (lenMod == 3)
                    v = va_arg(ap, size_t);
                else
                    v = va_arg(ap, unsigned int);
                std::wstring digits = NumToStr(v, conv == L'u' ? 10 : 16, width, pad);
                if (conv == L'x') {
                    for (auto& c : digits) {
                        if (c >= L'A' && c <= L'F') c = static_cast<wchar_t>(c - L'A' + L'a');
                    }
                }
                r += digits;
                break;
            }
            case L'p': {
                void* v = va_arg(ap, void*);
                r += L"0x";
                r += NumToStr(static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(v)), 16, 1, L'0');
                break;
            }
            case L'c': {
                r.push_back(static_cast<wchar_t>(va_arg(ap, int)));
                break;
            }
            default:
                r.push_back(L'%');
                if (conv) r.push_back(conv);
                break;
        }
    }
    return r;
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

void EnsureDir(const std::wstring& dir) {
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
}

std::wstring ComputeDataDir() {
    std::wstring dir;
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &known)) && known) {
        dir = known;
        CoTaskMemFree(known);
    } else {
        wchar_t buf[MAX_PATH * 2] = {};
        DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, _countof(buf));
        if (n > 0 && n < _countof(buf)) dir = buf;
    }
    if (dir.empty()) {
        std::wstring exe = GetModulePath();
        size_t pos = exe.find_last_of(L"\\/");
        dir = (pos == std::wstring::npos) ? L"." : exe.substr(0, pos);
    }
    if (!dir.empty() && dir.back() != L'\\') dir.push_back(L'\\');
    dir += L"PptResume";
    EnsureDir(dir);
    return dir;
}

CRITICAL_SECTION& LogLock() {
    static CRITICAL_SECTION cs;
    static bool init = [] {
        InitializeCriticalSection(&cs);
        return true;
    }();
    (void)init;
    return cs;
}

}  // namespace

std::wstring WFormat(const wchar_t* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::wstring r = FormatV(fmt, ap);
    va_end(ap);
    return r;
}

std::wstring ToLowerInvariant(std::wstring s) {
    if (s.empty()) return s;
    int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr, 0);
    if (n > 0) {
        std::wstring out(n, L'\0');
        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.c_str(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr, 0);
        return out;
    }
    return s;
}

std::wstring NormalizeDocKey(const std::wstring& path) {
    std::wstring s = path;
    for (auto& c : s) {
        if (c == L'/') c = L'\\';
    }
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r' || s.back() == L'\n')) s.pop_back();
    return ToLowerInvariant(std::move(s));
}

std::wstring FileNameOf(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

bool HasPathShape(const std::wstring& path) {
    if (path.empty()) return false;
    if (path.find(L"://") != std::wstring::npos) return true;
    return path.find(L'\\') != std::wstring::npos || path.find(L'/') != std::wstring::npos;
}

bool LooksLikeDocumentPath(const std::wstring& path) {
    if (!HasPathShape(path)) return false;
    if (path.find(L"://") != std::wstring::npos) return true;  // cloud / web document
    if (path.size() >= 2 && path[1] == L':') {                 // drive-letter path must exist
        return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    }
    return true;  // UNC or other rooted path
}

std::wstring GetDataDir() {
    static std::wstring dir = ComputeDataDir();
    return dir;
}

std::wstring GetModulePath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return std::wstring();
        if (n < buf.size() - 1) {
            buf.resize(n);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

void Log(const std::wstring& line) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::wstring full = WFormat(L"[%04d-%02d-%02d %02d:%02d:%02d.%03d] ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds) + line + L"\r\n";
    std::string utf8 = WideToUtf8(full);

    EnterCriticalSection(&LogLock());
    std::wstring file = GetDataDir() + L"\\PptResume.log";
    // Rotate once the file has grown past ~1 MB. The size is checked on every
    // append (not only on the first one of the process), so a long-running
    // instance keeps the log bounded instead of growing until the next restart.
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &fad) && fad.nFileSizeHigh == 0 && fad.nFileSizeLow > 1024 * 1024) {
        DeleteFileW(file.c_str());
    }
    HANDLE h = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
        CloseHandle(h);
    }
    LeaveCriticalSection(&LogLock());
}

void LogFormat(const wchar_t* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::wstring line = FormatV(fmt, ap);
    va_end(ap);
    Log(line);
}
