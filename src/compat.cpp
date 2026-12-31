// compat.cpp
#include "compat.h"

#include "util.h"

#include <tlhelp32.h>

std::vector<std::wstring> DetectSeewoProcesses() {
    std::vector<std::wstring> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;

    static const wchar_t* const kKeys[] = {L"seewo", L"classhelper", L"easinote", L"easynote", L"swclass"};
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            const std::wstring lower = ToLowerInvariant(pe.szExeFile);
            if (lower == L"pptresume.exe") continue;
            bool hit = false;
            for (const wchar_t* k : kKeys) {
                if (lower.find(k) != std::wstring::npos) {
                    hit = true;
                    break;
                }
            }
            if (!hit) continue;
            bool dup = false;
            for (const auto& e : out) {
                if (_wcsicmp(e.c_str(), pe.szExeFile) == 0) {
                    dup = true;
                    break;
                }
            }
            if (!dup) out.push_back(pe.szExeFile);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return out;
}
