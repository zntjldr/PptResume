// settings.cpp
#include "settings.h"

#include "util.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace {

constexpr wchar_t kFileName[] = L"settings.json";

bool ReadAll(const std::wstring& path, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || size.QuadPart > 256 * 1024) {
        CloseHandle(h);
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    DWORD total = 0;
    bool ok = true;
    while (total < out.size()) {
        DWORD got = 0;
        if (!ReadFile(h, out.data() + total, static_cast<DWORD>(out.size() - total), &got, nullptr) || got == 0) {
            ok = false;
            break;
        }
        total += got;
    }
    CloseHandle(h);
    if (!ok) {
        out.clear();
        return false;
    }
    return true;
}

bool FindValuePos(const std::string& s, const char* key, size_t& pos) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = s.find(needle);
    if (p == std::string::npos) return false;
    p = s.find(':', p + needle.size());
    if (p == std::string::npos) return false;
    pos = p + 1;
    return true;
}

void SkipWs(const std::string& s, size_t& p) {
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) ++p;
}

bool ReadInt(const std::string& s, const char* key, int& out) {
    size_t p = 0;
    if (!FindValuePos(s, key, p)) return false;
    SkipWs(s, p);
    if (p >= s.size()) return false;
    bool neg = false;
    if (s[p] == '-') {
        neg = true;
        ++p;
    }
    if (p >= s.size() || s[p] < '0' || s[p] > '9') return false;
    long long v = 0;
    while (p < s.size() && s[p] >= '0' && s[p] <= '9') {
        v = v * 10 + (s[p] - '0');
        if (v > 1000000) break;
        ++p;
    }
    out = static_cast<int>(neg ? -v : v);
    return true;
}

bool ReadBool(const std::string& s, const char* key, bool& out) {
    size_t p = 0;
    if (!FindValuePos(s, key, p)) return false;
    SkipWs(s, p);
    if (s.compare(p, 4, "true") == 0) {
        out = true;
        return true;
    }
    if (s.compare(p, 5, "false") == 0) {
        out = false;
        return true;
    }
    return false;
}

bool WriteTextFile(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);
    return ok && written == data.size();
}

}  // namespace

std::wstring Settings::FilePath() {
    return GetDataDir() + L"\\" + kFileName;
}

bool Settings::Load() {
    touchMode = kTouchAuto;
    timeoutSeconds = 20;
    sound = true;

    std::string text;
    if (!ReadAll(FilePath(), text)) return true;  // missing file: defaults are fine

    int iv = 0;
    bool bv = false;
    if (ReadInt(text, "touchMode", iv) && iv >= kTouchAuto && iv <= kTouchOff) touchMode = iv;
    if (ReadInt(text, "timeoutSeconds", iv)) {
        if (iv == 0) {
            timeoutSeconds = 0;
        } else {
            timeoutSeconds = std::clamp(iv, 5, 120);
        }
    }
    if (ReadBool(text, "sound", bv)) sound = bv;
    return true;
}

bool Settings::Save() const {
    std::string out = "{\n  \"app\": \"PptResume\",\n  \"version\": 1,\n  \"settings\": {\n    \"touchMode\": ";
    out += std::to_string(touchMode);
    out += ",\n    \"timeoutSeconds\": ";
    out += std::to_string(timeoutSeconds);
    out += ",\n    \"sound\": ";
    out += sound ? "true" : "false";
    out += "\n  }\n}\n";

    const std::wstring path = FilePath();
    const std::wstring tmp = path + L".tmp";
    bool ok = WriteTextFile(tmp, out) && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        ok = WriteTextFile(path, out);
    }
    return ok;
}

bool HasTouchScreen() {
    const int d = GetSystemMetrics(SM_DIGITIZER);
    const bool ready = (d & NID_READY) != 0;
    const bool touch = (d & (NID_INTEGRATED_TOUCH | NID_EXTERNAL_TOUCH)) != 0;
    if (ready && touch) return true;
    return GetSystemMetrics(SM_MAXIMUMTOUCHES) > 0;
}

bool UseTouchLayout(const Settings& s) {
    switch (s.touchMode) {
        case kTouchOn:
            return true;
        case kTouchOff:
            return false;
        default:
            return HasTouchScreen();
    }
}
