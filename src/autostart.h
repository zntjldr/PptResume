// autostart.h — per-user "run at logon" entry (HKCU\...\Run).
#pragma once

#include <string>

bool IsAutoStartEnabled();
bool SetAutoStartEnabled(bool enable);

// One-time "welcome" balloon marker, stored under HKCU\Software\PptResume.
bool TakeFirstRunFlag();
