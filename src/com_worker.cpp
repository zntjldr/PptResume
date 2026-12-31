// com_worker.cpp
#include "com_worker.h"

#include <objbase.h>
#include <process.h>

#include <utility>

namespace comwork {

struct Worker::Impl {
    CRITICAL_SECTION cs{};
    HANDLE wake = nullptr;
    HANDLE thread = nullptr;
    bool stop = false;

    Kind reqKind = Kind::None;
    unsigned long long reqId = 0;
    std::wstring reqPath;
    int reqPage = 0;
    bool reqActivate = false;
    ULONGLONG queuedAt = 0;

    Kind inFlightKind = Kind::None;
    unsigned long long inFlightId = 0;
    ULONGLONG inFlightSince = 0;
    unsigned long long nextId = 0;

    DWORD threadId = 0;
    bool cancelFlag = false;

    HWND notify = nullptr;
    UINT msg = 0;

    Impl() {
        InitializeCriticalSection(&cs);
        wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }
    ~Impl() {
        if (wake) CloseHandle(wake);
        DeleteCriticalSection(&cs);
    }
};

Worker::Worker() = default;

Worker::~Worker() { Stop(); }

bool Worker::Start(HWND notifyWnd, UINT notifyMsg) {
    if (impl_ && impl_->thread) return true;
    if (!impl_) impl_ = std::make_shared<Impl>();
    impl_->notify = notifyWnd;
    impl_->msg = notifyMsg;
    impl_->stop = false;
    auto* holder = new std::shared_ptr<Impl>(impl_);
    uintptr_t h = _beginthreadex(nullptr, 0, &Worker::ThreadThunk, holder, 0, nullptr);
    if (!h) {
        delete holder;
        return false;
    }
    impl_->thread = reinterpret_cast<HANDLE>(h);
    return true;
}

void Worker::Stop() {
    if (!impl_) return;
    std::shared_ptr<Impl> s = impl_;
    DWORD tid = 0;
    bool busy = false;
    EnterCriticalSection(&s->cs);
    s->stop = true;
    s->reqKind = Kind::None;
    if (s->inFlightId != 0) {
        busy = true;
        s->cancelFlag = true;
    }
    tid = s->threadId;
    LeaveCriticalSection(&s->cs);
    SetEvent(s->wake);
    if (busy && tid != 0) CoCancelCall(tid, 0);
    if (s->thread) {
        if (WaitForSingleObject(s->thread, 1500) == WAIT_OBJECT_0) CloseHandle(s->thread);
        // If the worker is stuck inside a dead server call, leave it behind; the
        // shared state stays alive through its own reference until process exit.
        s->thread = nullptr;
    }
    impl_.reset();
}

bool Worker::Busy() const {
    if (!impl_) return false;
    auto& s = *impl_;
    EnterCriticalSection(&s.cs);
    const bool b = s.reqKind != Kind::None || s.inFlightId != 0;
    LeaveCriticalSection(&s.cs);
    return b;
}

ULONGLONG Worker::BusySince() const {
    if (!impl_) return 0;
    auto& s = *impl_;
    ULONGLONG t = 0;
    EnterCriticalSection(&s.cs);
    if (s.reqKind != Kind::None)
        t = s.queuedAt;
    else if (s.inFlightId != 0)
        t = s.inFlightSince;
    LeaveCriticalSection(&s.cs);
    return t;
}

unsigned long long Worker::CurrentOpId() const {
    if (!impl_) return 0;
    auto& s = *impl_;
    unsigned long long id = 0;
    EnterCriticalSection(&s.cs);
    id = (s.reqKind != Kind::None) ? s.reqId : s.inFlightId;
    LeaveCriticalSection(&s.cs);
    return id;
}

Kind Worker::CurrentKind() const {
    if (!impl_) return Kind::None;
    auto& s = *impl_;
    Kind k = Kind::None;
    EnterCriticalSection(&s.cs);
    k = (s.reqKind != Kind::None) ? s.reqKind : s.inFlightKind;
    LeaveCriticalSection(&s.cs);
    return k;
}

bool Worker::RequestScan() {
    if (!impl_) return false;
    auto& s = *impl_;
    EnterCriticalSection(&s.cs);
    if (s.stop || s.reqKind != Kind::None || s.inFlightId != 0) {
        LeaveCriticalSection(&s.cs);
        return false;
    }
    s.reqKind = Kind::Scan;
    s.reqId = ++s.nextId;
    s.reqPath.clear();
    s.reqPage = 0;
    s.reqActivate = false;
    s.cancelFlag = false;
    s.queuedAt = GetTickCount64();
    LeaveCriticalSection(&s.cs);
    SetEvent(s.wake);
    return true;
}

bool Worker::RequestJump(const std::wstring& path, int page, bool activate) {
    if (!impl_) return false;
    auto& s = *impl_;
    EnterCriticalSection(&s.cs);
    if (s.stop || s.reqKind != Kind::None || s.inFlightId != 0) {
        LeaveCriticalSection(&s.cs);
        return false;
    }
    s.reqKind = Kind::Jump;
    s.reqId = ++s.nextId;
    s.reqPath = path;
    s.reqPage = page;
    s.reqActivate = activate;
    s.cancelFlag = false;
    s.queuedAt = GetTickCount64();
    LeaveCriticalSection(&s.cs);
    SetEvent(s.wake);
    return true;
}

bool Worker::CancelInFlight() {
    if (!impl_) return false;
    auto& s = *impl_;
    DWORD tid = 0;
    EnterCriticalSection(&s.cs);
    if (s.reqKind == Kind::None && s.inFlightId == 0) {
        LeaveCriticalSection(&s.cs);
        return false;
    }
    s.cancelFlag = true;
    tid = s.threadId;
    LeaveCriticalSection(&s.cs);
    if (tid == 0) return false;
    return SUCCEEDED(CoCancelCall(tid, 0));
}

unsigned __stdcall Worker::ThreadThunk(void* param) {
    std::shared_ptr<Impl> s = *static_cast<std::shared_ptr<Impl>*>(param);
    delete static_cast<std::shared_ptr<Impl>*>(param);

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    CoEnableCallCancellation(nullptr);
    {
        EnterCriticalSection(&s->cs);
        s->threadId = GetCurrentThreadId();
        LeaveCriticalSection(&s->cs);
    }

    for (;;) {
        WaitForSingleObject(s->wake, INFINITE);
        Kind kind = Kind::None;
        unsigned long long id = 0;
        std::wstring path;
        int page = 0;
        bool activate = false;
        {
            EnterCriticalSection(&s->cs);
            if (s->stop) {
                LeaveCriticalSection(&s->cs);
                break;
            }
            if (s->reqKind != Kind::None) {
                kind = s->reqKind;
                id = s->reqId;
                path = s->reqPath;
                page = s->reqPage;
                activate = s->reqActivate;
                s->reqKind = Kind::None;
                s->inFlightKind = kind;
                s->inFlightId = id;
                s->inFlightSince = GetTickCount64();
            }
            LeaveCriticalSection(&s->cs);
        }
        if (kind == Kind::None) continue;

        Result* res = new Result();
        res->kind = kind;
        res->path = path;
        res->page = page;
        res->activate = activate;
        if (kind == Kind::Scan) {
            res->scan = host::ScanOpenDocuments();
        } else {
            res->jump = host::JumpToPage(path, page, activate);
        }

        bool canceled = false;
        {
            EnterCriticalSection(&s->cs);
            canceled = s->cancelFlag;
            s->inFlightKind = Kind::None;
            s->inFlightId = 0;
            s->inFlightSince = 0;
            LeaveCriticalSection(&s->cs);
        }
        res->canceled = canceled;
        if (!PostMessageW(s->notify, s->msg, 0, reinterpret_cast<LPARAM>(res))) delete res;
    }

    CoDisableCallCancellation(nullptr);
    if (SUCCEEDED(hr)) CoUninitialize();
    {
        EnterCriticalSection(&s->cs);
        s->threadId = 0;
        LeaveCriticalSection(&s->cs);
    }
    return 0;
}

}  // namespace comwork
