// util.h — string, path and logging helpers.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <string>

// Wide printf-like formatter implemented locally so behaviour does not depend on
// the CRT's handling of wide %s. Supports %s %c %d %i %u %x %X %p %% with optional
// 0/- flags, width, and l/ll/z length modifiers.
std::wstring WFormat(const wchar_t* fmt, ...);

std::wstring ToLowerInvariant(std::wstring s);
std::wstring NormalizeDocKey(const std::wstring& path);
std::wstring FileNameOf(const std::wstring& path);

// True for paths that can identify a real, reopenable document: a URL-style
// address, a UNC path, or an existing file on a drive. Unsaved presentations
// report plain titles such as "演示文稿1" and are rejected.
bool LooksLikeDocumentPath(const std::wstring& path);
// Weaker shape test used when loading old records: contains a separator or a scheme.
bool HasPathShape(const std::wstring& path);

// %APPDATA%\PptResume (created on demand).
std::wstring GetDataDir();
std::wstring GetModulePath();

// Appends a timestamped UTF-8 line to %APPDATA%\PptResume\PptResume.log.
void Log(const std::wstring& line);
void LogFormat(const wchar_t* fmt, ...);
