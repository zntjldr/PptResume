// com_worker.h — background COM worker with call cancellation.
//
// All automation calls (ROT scanning, jumping) run on a dedicated STA thread
// so the tray UI never freezes if WPS / PowerPoint is slow to answer. The UI
// thread can cancel an out-of-proc call that has been pending too long.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <memory>
#include <string>

#include "wps_host.h"

namespace comwork {

enum class Kind { None, Scan, Jump };

// Heap-allocated result posted to the UI window via `notifyMsg` (lParam).
struct Result {
    Kind kind = Kind::None;
    bool canceled = false;
    host::ScanResult scan;
    host::JumpStatus jump = host::JumpStatus::Failed;
    std::wstring path;
    int page = 0;
    bool activate = false;
};

class Worker {
public:
    Worker();
    ~Worker();
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    bool Start(HWND notifyWnd, UINT notifyMsg);
    void Stop();

    bool Busy() const;
    // Tick (GetTickCount64) when the current request was submitted, 0 if idle.
    ULONGLONG BusySince() const;
    unsigned long long CurrentOpId() const;
    Kind CurrentKind() const;

    // Return false if another request is still pending/active.
    bool RequestScan();
    bool RequestJump(const std::wstring& path, int page, bool activate);
    // Marks the current request canceled and calls CoCancelCall on the worker.
    bool CancelInFlight();

private:
    struct Impl;
    static unsigned __stdcall ThreadThunk(void* param);
    std::shared_ptr<Impl> impl_;
};

}  // namespace comwork
