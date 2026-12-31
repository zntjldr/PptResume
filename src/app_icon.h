// app_icon.h — draws the app/tray icon at runtime with GDI+ (no .ico resource needed).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

bool InitIconFactory();
void ShutdownIconFactory();

// Returns a newly created HICON (caller owns it, DestroyIcon to free). Returns
// nullptr when GDI+ is unavailable.
HICON CreateSlideAppIcon(int sizePx);
