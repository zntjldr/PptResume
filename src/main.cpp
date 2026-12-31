// main.cpp — 演示续播助手 (PptResume)
//
// A small tray utility that watches open WPS Presentation / PowerPoint decks
// through COM, remembers the page the user was on when a deck closes, and asks
// "jump back to page N?" the next time the same deck is opened.
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include "app_icon.h"
#include "autostart.h"
#include "com_worker.h"
#include "presentation_gate.h"
#include "prompt_window.h"
#include "settings.h"
#include "settings_window.h"
#include "store.h"
#include "tray.h"
#include "util.h"
#include "wps_host.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kAppTitle[] = L"演示续播助手";
// GUID-based names keep our windows and mutex clear of generic names that other
// tools (classroom helpers, tray utilities) might also use.
constexpr wchar_t kMainClassName[] = L"PptResume.Main.{4F1C2A7B-9D3E-4C58-A1B6-2E7D9C0F5A31}";
constexpr wchar_t kMutexName[] = L"Local\\PptResume.SingleInstance.{D4F6A8B0-3C5E-4A7B-9D1F-2E4A6C8B0D35}";
constexpr wchar_t kOpenSettingsMsgName[] = L"PptResume.OpenSettings.{E5A7B9C1-4D6F-4B8C-AE20-3F5B7D9C1E46}";

constexpr UINT_PTR kTimerPoll = 1;
constexpr UINT_PTR kTimerFlush = 2;
constexpr UINT kPollIntervalMs = 250;
constexpr UINT kFlushIntervalMs = 1500;
constexpr UINT kTrayCallbackMsg = WM_APP + 10;
constexpr UINT kComResultMsg = WM_APP + 11;
constexpr ULONGLONG kCloseDebounceMs = 700;
constexpr ULONGLONG kScanTimeoutMs = 1500;
constexpr ULONGLONG kJumpTimeoutMs = 2500;
// A jump can be asked for while WPS is still loading the deck or is blocked by
// its own modal dialog (e.g. "以下只读嵌入字体未加载"). Such a jump is retried
// quietly for this long before the failure is reported.
constexpr ULONGLONG kJumpRetryWindowMs = 60000;
constexpr int kJumpMaxAttempts = 24;

constexpr UINT kCmdOpenData = 40001;
constexpr UINT kCmdAutoStart = 40002;
constexpr UINT kCmdAbout = 40003;
constexpr UINT kCmdExit = 40004;
constexpr UINT kCmdSettings = 40005;

class App {
public:
    int Run(HINSTANCE hInst, const std::wstring& cmdLine);

private:
    static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool Init(HINSTANCE hInst);
    void Shutdown();

    void OnPollTimer();
    bool DocTitleOpen(const std::wstring& path);
    void AppendTitleHints(std::map<std::wstring, host::LiveDoc>& cur);
    void ApplyScan(host::ScanResult&& scan, bool allowClose = true, bool fromTitleHint = false);
    void OnComResult(comwork::Result&& res);
    void FinishJump(host::JumpStatus status, bool canceled);
    void OnTrayEvent(HWND hwnd, LPARAM lParam);
    void ShowTrayMenu(HWND hwnd);
    void OnTrayCommand(HWND hwnd, UINT cmd);
    void ShowAbout(HWND hwnd);
    void OpenSettings();
    void UpdateTrayTip();
    std::wstring MakeTrayTip() const;
    void TryStartNextPrompt();
    void StartPrompt(const std::wstring& key);
    void OnPromptDecided(const std::wstring& key, PromptResult result);
    void SyncSettingsRecords();

    struct OpenState {
        std::wstring path;
        int page = 0;
        bool pageKnown = false;
        int total = 0;
        bool presenting = false;
        ULONGLONG missingSince = 0;  // 0 while the doc is present
        int holdPage = 0;            // ignore this stale page until the deck moves elsewhere
        bool syntheticOnly = false;  // only ever seen via window-title hints, never confirmed by COM
        bool startupAdopt = false;   // title-hint doc adopted silently at start-up, real page still pending
        // >0: the reminder was dismissed without a choice. While the deck stays on
        // slide 1 the saved record must not be overwritten with 1, otherwise an
        // ignored/overlooked reminder would silently erase the saved page.
        int keepSavedWhileFirst = 0;
    };
    struct Candidate {
        std::wstring path;
        int savedPage = 1;
        int totalAtOpen = 0;
    };
    struct PendingJump {
        std::wstring key;
        std::wstring path;
        int targetPage = 1;
        bool activate = false;
        bool jumpBack = false;   // true: "回到第 N 页"; false: "从头开始"
        bool byUser = false;     // start-over chosen by tap (may activate the window)
        bool dispatched = false; // request sent to the COM worker
        bool abandoned = false;  // document disappeared while the jump was in flight
        int total = 0;
        int observed = 0;        // page seen before a start-over jump
        int savedPage = 1;       // record page before a start-over jump (restored if the jump never applies)
        int attempts = 0;        // dispatch attempts so far (temporary failures are retried)
        ULONGLONG notBefore = 0; // earliest next dispatch tick
        ULONGLONG deadline = 0;  // give up retrying after this tick count
    };

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    HICON trayIcon_ = nullptr;
    bool trayIconOwned_ = false;
    UINT taskbarCreatedMsg_ = 0;
    UINT openSettingsMsg_ = 0;
    TrayIcon tray_;
    ResumeStore store_{GetDataDir() + L"\\resume.json"};
    Settings settings_;
    PromptWindow prompt_;
    SettingsWindow settingsWin_;
    bool startWithSettings_ = false;

    bool seeded_ = false;
    // Lower-cased file names of WPS document windows already visible on the
    // very first poll, i.e. decks that were open before the tool started. They
    // are adopted silently; a title that shows up later belongs to a deck the
    // user opened after start-up and goes through the normal reminder flow.
    bool startupTitlesTaken_ = false;
    std::set<std::wstring> startupTitles_;
    std::map<std::wstring, OpenState> live_;     // key -> open document state
    std::map<std::wstring, Candidate> pending_;  // docs waiting for a prompt decision
    std::vector<std::wstring> queue_;            // prompt order
    std::set<std::wstring> prompted_;            // keys already prompted during this open session
    std::wstring activeKey_;                     // key whose prompt is on screen
    size_t lastTipCount_ = static_cast<size_t>(-1);
    unsigned long long seenStoreRev_ = 0;        // last store revision shown in the settings window

    PresentationGate gate_;                      // passive WPS/PowerPoint loading detector
    comwork::Worker worker_;                     // background STA for all automation calls
    std::optional<PendingJump> jump_;            // jump waiting to be dispatched / in flight
    unsigned long long cancelSentForOp_ = 0;     // worker op id we already asked to cancel
    ULONGLONG comCooldownUntil_ = 0;             // backend pause after a timed-out call
    int comCancelStreak_ = 0;
    bool gatePausedLogged_ = false;
    ULONGLONG lastHandleProbe_ = 0;              // last open-file-handle probe for title hints
};

// ---------------------------------------------------------------------------
// Lifetime
// ---------------------------------------------------------------------------

int App::Run(HINSTANCE hInst, const std::wstring& cmdLine) {
    hInst_ = hInst;
    startWithSettings_ = cmdLine.find(L"--settings") != std::wstring::npos;

    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        if (startWithSettings_) {
            // Already running: just ask the running instance to show its settings window.
            UINT msg = RegisterWindowMessageW(kOpenSettingsMsgName);
            if (msg != 0) PostMessageW(HWND_BROADCAST, msg, 0, 0);
        } else {
            MessageBoxW(nullptr, L"演示续播助手已经在后台运行。\n\n轻点任务栏通知区域（托盘）里的图标即可打开设置。", kAppTitle,
                        MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    }

    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    InitIconFactory();
    // Unified pointer input: mouse, touch and pen all arrive as WM_POINTER*,
    // which gives touch screens immediate press feedback. No hooks involved.
    BOOL ptrOk = EnableMouseInPointer(TRUE);

    int rc = 0;
    if (!Init(hInst)) {
        MessageBoxW(nullptr, L"初始化失败，程序无法启动。", kAppTitle, MB_OK | MB_ICONERROR);
        rc = 1;
    } else {
        LogFormat(L"pointer input mode: %s", ptrOk ? L"WM_POINTER" : L"legacy mouse");
        if (startWithSettings_) OpenSettings();
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        rc = static_cast<int>(msg.wParam);
        Shutdown();
    }

    ShutdownIconFactory();
    if (SUCCEEDED(hrCom)) CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return rc;
}

std::wstring App::MakeTrayTip() const {
    return WFormat(L"演示续播助手 · 已记录 %zu 篇\n轻点打开设置 · 右键打开菜单", store_.Count());
}

bool App::Init(HINSTANCE hInst) {
    LogFormat(L"==== %s started (exe: %s)", kAppTitle, GetModulePath().c_str());
    if (!store_.Load()) {
        Log(L"resume.json is unreadable; starting with an empty store (a .bad copy is kept)");
        CopyFileW(store_.file_path().c_str(), (store_.file_path() + L".bad").c_str(), FALSE);
    }
    LogFormat(L"loaded %zu record(s)", store_.Count());
    settings_.Load();
    LogFormat(L"settings: touchMode=%d timeoutSeconds=%d sound=%d (touch screen detected: %d)", settings_.touchMode, settings_.timeoutSeconds,
              settings_.sound ? 1 : 0, HasTouchScreen() ? 1 : 0);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &App::MainWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kMainClassName;
    if (!RegisterClassExW(&wc)) return false;
    hwnd_ = CreateWindowExW(0, kMainClassName, kAppTitle, WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    openSettingsMsg_ = RegisterWindowMessageW(kOpenSettingsMsgName);

    // All ROT/COM work runs on a worker thread so a slow WPS/PowerPoint can
    // never freeze this UI, and timed-out calls can be cancelled.
    if (!worker_.Start(hwnd_, kComResultMsg)) {
        Log(L"failed to start COM worker thread");
        return false;
    }

    int iconSize = GetSystemMetrics(SM_CXSMICON);
    if (iconSize < 16) iconSize = 32;
    trayIcon_ = CreateSlideAppIcon(iconSize);
    trayIconOwned_ = trayIcon_ != nullptr;
    if (!trayIcon_) trayIcon_ = LoadIconW(nullptr, IDI_APPLICATION);

    lastTipCount_ = store_.Count();
    if (!tray_.Add(hwnd_, kTrayCallbackMsg, trayIcon_, MakeTrayTip())) Log(L"failed to add tray icon");

    SetTimer(hwnd_, kTimerPoll, kPollIntervalMs, nullptr);
    SetTimer(hwnd_, kTimerFlush, kFlushIntervalMs, nullptr);

    if (TakeFirstRunFlag()) {
        tray_.ShowBalloon(kAppTitle, L"已在后台运行：关闭演示文稿时记住当前页码，下次打开时提醒是否跳回。轻点托盘图标可打开设置。",
                          NIIF_INFO | NIIF_NOSOUND);
    }
    Log(L"initialized");
    return true;
}

void App::Shutdown() {
    worker_.Stop();
    jump_.reset();
    settingsWin_.Close();
    prompt_.Dismiss();
    activeKey_.clear();
    store_.Save(true);
    tray_.Remove();
    if (trayIcon_ && trayIconOwned_) DestroyIcon(trayIcon_);
    trayIcon_ = nullptr;
    LogFormat(L"==== stopped (%zu record(s) saved)", store_.Count());
}

LRESULT CALLBACK App::MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<App*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
    }
    auto* self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->Handle(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT App::Handle(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (openSettingsMsg_ != 0 && msg == openSettingsMsg_) {
        OpenSettings();
        return 0;
    }
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        // Explorer restarted: re-add the tray icon.
        lastTipCount_ = store_.Count();
        tray_.Add(hwnd, kTrayCallbackMsg, trayIcon_, MakeTrayTip());
        return 0;
    }
    switch (msg) {
        case WM_TIMER:
            if (wParam == kTimerPoll) {
                OnPollTimer();
                return 0;
            }
            if (wParam == kTimerFlush) {
                store_.Save(false);
                return 0;
            }
            break;
        case kComResultMsg: {
            std::unique_ptr<comwork::Result> res(reinterpret_cast<comwork::Result*>(lParam));
            if (res) OnComResult(std::move(*res));
            return 0;
        }
        case kTrayCallbackMsg:
            OnTrayEvent(hwnd, lParam);
            return 0;
        case WM_QUERYENDSESSION:
            store_.Save(true);
            return TRUE;
        case WM_ENDSESSION:
            if (wParam) store_.Save(true);
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kTimerPoll);
            KillTimer(hwnd, kTimerFlush);
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Tray / menu
// ---------------------------------------------------------------------------

void App::UpdateTrayTip() {
    lastTipCount_ = store_.Count();
    tray_.UpdateTip(MakeTrayTip());
}

void App::OnTrayEvent(HWND hwnd, LPARAM lParam) {
    switch (static_cast<UINT>(lParam)) {
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            ShowTrayMenu(hwnd);
            break;
        case WM_LBUTTONUP:
        case NIN_SELECT:
        case NIN_KEYSELECT:
            // Light tap / click opens the settings window (touch friendly default action).
            OpenSettings();
            break;
        default:
            break;
    }
}

void App::OpenSettings() {
    SettingsContext ctx;
    ctx.settings = &settings_;
    ctx.store = &store_;
    ctx.isAutoStart = [] { return IsAutoStartEnabled(); };
    ctx.setAutoStart = [](bool enable) { return SetAutoStartEnabled(enable); };
    ctx.onSettingsChanged = [this] {
        bool ok = settings_.Save();
        LogFormat(L"settings saved: touchMode=%d timeoutSeconds=%d sound=%d (%s)", settings_.touchMode, settings_.timeoutSeconds,
                  settings_.sound ? 1 : 0, ok ? L"ok" : L"failed");
        UpdateTrayTip();
    };
    ctx.onRecordsChanged = [this] {
        store_.Save(true);
        UpdateTrayTip();
        // The settings window already reloaded its own copy; remember the
        // revision so the next poll does not refresh it a second time.
        seenStoreRev_ = store_.revision();
        LogFormat(L"records updated from settings window (%zu left)", store_.Count());
    };
    ctx.openDataFolder = [this] { ShellExecuteW(hwnd_, L"open", GetDataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
    if (!settingsWin_.Open(hInst_, ctx)) {
        Log(L"settings window failed to open");
    } else {
        seenStoreRev_ = store_.revision();
        Log(L"settings window opened");
    }
}

void App::SyncSettingsRecords() {
    if (!settingsWin_.hwnd()) return;
    if (seenStoreRev_ == store_.revision()) return;
    seenStoreRev_ = store_.revision();
    settingsWin_.RefreshRecords();
}

void App::ShowTrayMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, kCmdSettings, L"设置(&S)…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdOpenData, L"打开数据文件夹(&D)");
    AppendMenuW(menu, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : MF_UNCHECKED), kCmdAutoStart, L"开机自动启动(&A)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdAbout, L"使用说明(&H)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"退出(&X)");
    SetMenuDefaultItem(menu, kCmdSettings, FALSE);

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    UINT cmd = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr));
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (cmd != 0) OnTrayCommand(hwnd, cmd);
}

void App::OnTrayCommand(HWND hwnd, UINT cmd) {
    switch (cmd) {
        case kCmdSettings:
            OpenSettings();
            break;
        case kCmdOpenData:
            ShellExecuteW(hwnd, L"open", GetDataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        case kCmdAutoStart: {
            bool enable = !IsAutoStartEnabled();
            if (SetAutoStartEnabled(enable)) {
                tray_.ShowBalloon(kAppTitle, enable ? L"已开启：登录 Windows 后自动在后台运行。" : L"已关闭开机自动启动。",
                                  NIIF_INFO | NIIF_NOSOUND);
                LogFormat(L"autostart -> %s", enable ? L"on" : L"off");
                if (settingsWin_.hwnd()) settingsWin_.RefreshState();
            } else {
                MessageBoxW(hwnd, L"无法写入开机启动项（注册表 HKCU\\...\\Run）。", kAppTitle, MB_OK | MB_ICONWARNING);
            }
            break;
        }
        case kCmdAbout:
            ShowAbout(hwnd);
            break;
        case kCmdExit:
            Log(L"exit requested from tray menu");
            store_.Save(true);
            DestroyWindow(hwnd);
            break;
        default:
            break;
    }
}

void App::ShowAbout(HWND hwnd) {
    std::wstring text =
        L"演示续播助手（PptResume）1.5.1\n\n"
        L"它会安静地待在托盘里，记录你每次关闭演示文稿时停留的页码；\n"
        L"下次打开同一份演示文稿时，会弹出提示，询问是否回到上次的页码。\n\n"
        L"· 优先适配 WPS 演示，同时兼容 Microsoft PowerPoint\n"
        L"· 放映中或编辑状态下关闭都会记录当前页\n"
        L"· 提示卡片不抢焦点：触屏轻点“回到第 N 页”即跳转；点“从头开始”才会回第 1 页；关窗或超时只收起提醒（不翻页、不改记录）\n"
        L"· 触控优化：检测到触摸屏时自动使用大按钮卡片，也可在设置中强制开/关\n"
        L"· 希沃兼容：不装全局钩子、不注册系统热键、不抢前台焦点、不注入演示软件\n"
        L"· 轻点托盘图标打开设置；记录保存在：";
    text += GetDataDir() + L"\\resume.json\n\n";
    text += L"右键（触屏长按）托盘图标可打开菜单：设置 / 打开数据文件夹 / 开机自动启动 / 使用说明 / 退出。";
    MessageBoxW(hwnd, text.c_str(), kAppTitle, MB_OK | MB_ICONINFORMATION);
}

// ---------------------------------------------------------------------------
// Core polling logic
// ---------------------------------------------------------------------------

// Scheduler, runs on the UI-thread timer. All automation calls happen on the
// worker thread and only when the passive gate says WPS / PowerPoint is not in
// the middle of starting or loading a document (see presentation_gate.h).
void App::OnPollTimer() {
    const ULONGLONG now = GetTickCount64();

    // Sample the passive gate first, even while a COM call is still in flight:
    // title hints below must not wait for a blocked scan to time out.
    const GateState gs = gate_.Sample(now);
    const bool gateBusy = (gs == GateState::WpsBusy || gs == GateState::PowerPointBusy);
    if (!startupTitlesTaken_) {
        startupTitlesTaken_ = true;
        for (const auto& t : gate_.DocTitles()) startupTitles_.insert(t);
    }
    if (gateBusy) {
        if (!gatePausedLogged_) {
            gatePausedLogged_ = true;
            const std::wstring& detail = gs == GateState::WpsBusy ? gate_.Detail() : std::wstring(L"PowerPoint splash");
            LogFormat(L"polling paused: %s [%s]",
                      gs == GateState::WpsBusy ? L"WPS is starting or loading a presentation" : L"PowerPoint is starting",
                      detail.c_str());
        }
    }
    if (!gateBusy && gate_.Allows() && now >= comCooldownUntil_) {
        if (gatePausedLogged_) {
            gatePausedLogged_ = false;
            Log(L"polling resumed");
        }
    }

    // Title hints (v1.4): a visible WPS document window names its deck even while
    // the deck is still loading or WPS is blocked by one of its own modal
    // dialogs (e.g. missing fonts). ROT moniker names give the full path without
    // calling into WPS, so the reminder can be offered right away instead of
    // staying silent until automation recovers. A hint document is added to
    // live_ once and then kept alive by the title check in ApplyScan; this only
    // polls for titles that are not represented in live_ yet.
    bool unseenTitle = false;
    if (!jump_) {
        for (const auto& t : gate_.DocTitles()) {
            bool known = false;
            for (const auto& kv : live_) {
                if (ToLowerInvariant(FileNameOf(kv.first)) == t) {
                    known = true;
                    break;
                }
            }
            if (!known) {
                unseenTitle = true;
                break;
            }
        }
    }
    if (unseenTitle) ApplyScan(host::ScanResult{}, false, /*fromTitleHint=*/true);

    if (worker_.Busy()) {
        const comwork::Kind kind = worker_.CurrentKind();
        const ULONGLONG limit = (kind == comwork::Kind::Jump) ? kJumpTimeoutMs : kScanTimeoutMs;
        const ULONGLONG since = worker_.BusySince();
        if (since != 0 && now - since > limit) {
            const unsigned long long op = worker_.CurrentOpId();
            if (op != 0 && cancelSentForOp_ != op) {
                cancelSentForOp_ = op;
                const bool ok = worker_.CancelInFlight();
                LogFormat(L"COM %s pending for %llu ms - cancel %s", kind == comwork::Kind::Jump ? L"jump" : L"scan",
                          static_cast<unsigned long long>(now - since), ok ? L"sent" : L"failed");
            }
        }
        return;
    }

    // A jump that is waiting for its next retry must not outlive its deck: if
    // the document is neither named by a WPS window title nor listed in the ROT
    // any more, the user closed it, so drop the request quietly.
    if (jump_ && !jump_->dispatched) {
        bool inRot = false;
        for (const auto& rp : host::EnumRotDocumentPaths()) {
            if (NormalizeDocKey(rp) == jump_->key) {
                inRot = true;
                break;
            }
        }
        if (!inRot && !DocTitleOpen(jump_->path)) {
            LogFormat(L"jump abandoned (document closed while waiting): %s -> page %d", jump_->path.c_str(), jump_->targetPage);
            jump_.reset();
        }
    }

    if (gateBusy || !gate_.Allows()) return;

    if (jump_) {
        if (!jump_->dispatched) {
            // An explicit jump is not held back by the scan cooldown: it has its
            // own retry backoff, so as soon as WPS answers again (e.g. the user
            // just closed the font dialog) the jump goes through.
            if (now >= jump_->notBefore && worker_.RequestJump(jump_->path, jump_->targetPage, jump_->activate)) {
                jump_->dispatched = true;
                ++jump_->attempts;
            }
            // Waiting for the next retry: WPS is usually still loading or blocked,
            // so do not run scans; a blocked scan would only stack another long
            // timeout on top of the retry delay.
            return;
        }
        return;
    }

    if (now < comCooldownUntil_) return;
    worker_.RequestScan();
}

// True while a visible WPS document window still names this file (by base name).
bool App::DocTitleOpen(const std::wstring& path) {
    const std::wstring fname = ToLowerInvariant(FileNameOf(path));
    for (const auto& t : gate_.DocTitles()) {
        if (t == fname) return true;
    }
    return false;
}

void App::OnComResult(comwork::Result&& res) {
    const ULONGLONG now = GetTickCount64();
    if (res.canceled) {
        if (res.kind == comwork::Kind::Jump) {
            // A jump has its own retry backoff (FinishJump) and must not inflate
            // the scan cooldown: WPS is typically just busy loading / blocked.
            Log(L"jump canceled after timeout - will retry");
            if (jump_ && jump_->dispatched) FinishJump(host::JumpStatus::Failed, true);
            return;
        }
        if (comCancelStreak_ < 4) ++comCancelStreak_;
        ULONGLONG cool = 3000ULL << (comCancelStreak_ - 1);
        if (cool > 30000ULL) cool = 30000ULL;
        comCooldownUntil_ = now + cool;
        LogFormat(L"scan canceled after timeout - pausing automation for %llu s", static_cast<unsigned long long>(cool / 1000));
        return;
    }
    comCancelStreak_ = 0;
    if (res.kind == comwork::Kind::Scan) {
        ApplyScan(std::move(res.scan));
    } else if (res.kind == comwork::Kind::Jump) {
        FinishJump(res.jump, false);
    }
}

void App::FinishJump(host::JumpStatus st, bool canceled) {
    if (!jump_) return;
    PendingJump pj = std::move(*jump_);
    jump_.reset();
    auto lit = live_.find(pj.key);

    const ULONGLONG nowTick = GetTickCount64();
    if (st != host::JumpStatus::Ok && !pj.abandoned && st != host::JumpStatus::BadPage && pj.attempts > 0 &&
        pj.attempts < kJumpMaxAttempts && nowTick < pj.deadline) {
        // WPS may still be loading the deck or blocked by one of its own modal
        // dialogs: keep the request and try again quietly instead of failing.
        pj.dispatched = false;
        ULONGLONG wait = 500ULL + 400ULL * static_cast<ULONGLONG>(pj.attempts);
        if (wait > 3000ULL) wait = 3000ULL;
        pj.notBefore = nowTick + wait;
        LogFormat(L"jump not ready (%s%s) - retry %d in %llu ms: %s -> page %d",
                  st == host::JumpStatus::NotFound ? L"not found" : L"failed", canceled ? L", canceled" : L"", pj.attempts + 1,
                  static_cast<unsigned long long>(wait), pj.path.c_str(), pj.targetPage);
        jump_ = std::move(pj);
        return;
    }

    if (pj.jumpBack) {
        if (st == host::JumpStatus::Ok) {
            LogFormat(L"jump ok: %s -> page %d", pj.path.c_str(), pj.targetPage);
            if (lit != live_.end()) {
                lit->second.page = pj.targetPage;
                lit->second.pageKnown = true;
                lit->second.holdPage = 0;
            }
        } else {
            LogFormat(L"jump failed (status %d%s): %s -> page %d", static_cast<int>(st), canceled ? L", canceled" : L"", pj.path.c_str(),
                      pj.targetPage);
            if (!pj.abandoned) {
                tray_.ShowBalloon(L"未能跳转",
                                  WFormat(L"无法切换到《%s》第 %d 页，请确认演示文稿仍处于打开状态。", FileNameOf(pj.path).c_str(), pj.targetPage),
                                  NIIF_WARNING | NIIF_NOSOUND);
            }
        }
    } else {
        const bool byUser = pj.byUser;
        if (lit != live_.end()) {
            LogFormat(L"%s (page 1) status %d%s: %s", byUser ? L"start over" : L"auto-skip", static_cast<int>(st),
                      canceled ? L", canceled" : L"", pj.path.c_str());
            const bool jumped = (st == host::JumpStatus::Ok);
            lit->second.page = 1;
            lit->second.pageKnown = true;
            // If the jump did not take effect, the deck keeps reporting its old
            // page on the next polls; hold the reset until the user really moves.
            lit->second.holdPage = jumped ? 0 : (pj.observed > 1 ? pj.observed : 0);
            if (!jumped && !pj.abandoned) {
                // Start-over could never be applied: the deck is still sitting on
                // its old page, so restore the record instead of leaving page 1.
                // When the page was never read (title-hint entry only), restore
                // the saved page and leave the page unknown so the next real scan
                // records whatever the deck really shows.
                const int restore = pj.observed > 1 ? pj.observed : (pj.observed == 0 && pj.savedPage > 1 ? pj.savedPage : 0);
                if (restore > 0) {
                    lit->second.page = restore;
                    lit->second.pageKnown = pj.observed > 1;
                    lit->second.holdPage = 0;
                    store_.Set(pj.path, restore, pj.total);
                    LogFormat(L"start over could not be applied - record restored to page %d: %s", restore, pj.path.c_str());
                }
            }
        }
        LogFormat(L"%s: %s (record reset to page 1)", byUser ? L"start over" : L"auto-skip", pj.path.c_str());
    }

    UpdateTrayTip();
    SyncSettingsRecords();
    TryStartNextPrompt();
}

void App::AppendTitleHints(std::map<std::wstring, host::LiveDoc>& cur) {
    const auto& titles = gate_.DocTitles();
    if (titles.empty()) return;
    auto represented = [&](const std::wstring& title) {
        for (const auto& kv : cur) {
            if (ToLowerInvariant(FileNameOf(kv.first)) == title) return true;
        }
        return false;
    };
    bool need = false;
    for (const auto& t : titles) {
        if (!represented(t)) {
            need = true;
            break;
        }
    }
    if (!need) return;

    // Moniker display names in the ROT already contain the full document path;
    // reading them does not call into WPS, so it works while WPS is blocked.
    // Some decks (e.g. one whose load was interrupted by WPS's "missing fonts"
    // dialog) never get a path moniker in the ROT at all, not even after the
    // dialog is dismissed. Their file is open in the WPS process though, so the
    // full path can be recovered from the process's open file handles. That
    // probe walks the system handle table, so it is throttled to twice a second.
    const std::vector<std::wstring> rotPaths = host::EnumRotDocumentPaths();
    const ULONGLONG now = GetTickCount64();
    bool handleProbed = false;
    std::vector<std::wstring> handlePaths;
    auto resolvePath = [&](const std::wstring& title) -> std::wstring {
        for (const auto& rp : rotPaths) {
            if (ToLowerInvariant(FileNameOf(rp)) != title) continue;
            if (cur.find(NormalizeDocKey(rp)) == cur.end()) return rp;
        }
        if (!handleProbed) {
            if (now - lastHandleProbe_ < 500) return std::wstring();
            lastHandleProbe_ = now;
            handlePaths = host::EnumOpenPresentationFilePaths();
            handleProbed = true;
        }
        for (const auto& hp : handlePaths) {
            if (ToLowerInvariant(FileNameOf(hp)) != title) continue;
            if (cur.find(NormalizeDocKey(hp)) == cur.end()) return hp;
        }
        return std::wstring();
    };
    for (const auto& t : titles) {
        if (represented(t)) continue;
        const std::wstring match = resolvePath(t);
        if (match.empty()) continue;
        const std::wstring key = NormalizeDocKey(match);
        if (cur.find(key) != cur.end()) continue;
        const DocRecord* rec = store_.Find(match);
        host::LiveDoc d;
        d.path = match;
        d.total = rec ? rec->total : 0;
        d.synthetic = true;
        cur.emplace(key, std::move(d));
    }
}

void App::ApplyScan(host::ScanResult&& scan, bool allowClose, bool fromTitleHint) {
    std::map<std::wstring, host::LiveDoc> cur;
    for (auto& d : scan.docs) cur[NormalizeDocKey(d.path)] = std::move(d);
    AppendTitleHints(cur);
    // An incomplete scan (a presentation is listed by the application but its
    // path cannot be read right now, e.g. WPS is blocked by one of its own
    // dialogs) cannot prove that a document missing from `cur` was closed.
    if (scan.incomplete > 0) allowClose = false;

    bool forceSave = false;
    const ULONGLONG now = GetTickCount64();

    // 1) Documents that disappeared: finalize after a short debounce so a transient
    //    ROT flicker (save / print / view switches) is not mistaken for a close.
    //    A deck whose file name is still shown by a visible WPS window is never
    //    closed here: while WPS is blocked by one of its own dialogs (or still
    //    loading), automation returns an empty list although the deck is open.
    for (auto it = live_.begin(); allowClose && it != live_.end();) {
        const std::wstring key = it->first;
        if (cur.find(key) != cur.end() || DocTitleOpen(it->second.path)) {
            it->second.missingSince = 0;
            ++it;
            continue;
        }
        if (it->second.missingSince == 0) {
            it->second.missingSince = now;
            ++it;
            continue;
        }
        if (now - it->second.missingSince < kCloseDebounceMs) {
            ++it;
            continue;
        }

        OpenState os = it->second;
        const bool jumpHere = jump_ && jump_->key == key;
        const bool waiting = pending_.count(key) > 0 || activeKey_ == key || jumpHere;
        const bool promptCancelled = (activeKey_ == key);
        if (waiting) {
            if (activeKey_ == key) {
                activeKey_.clear();
                prompt_.Dismiss();
                LogFormat(L"prompt cancelled (document closed): %s", os.path.c_str());
            }
            pending_.erase(key);
            queue_.erase(std::remove(queue_.begin(), queue_.end(), key), queue_.end());
            if (jumpHere) {
                if (jump_->dispatched)
                    jump_->abandoned = true;
                else
                    jump_.reset();  // record was already reset / set by the decision
            }
        } else if (!os.syntheticOnly && os.pageKnown && os.page >= 1 && os.keepSavedWhileFirst == 0) {
            store_.Set(os.path, os.page, os.total);
            // Closing a deck counts as using its record, even if the page did not move.
            store_.Touch(os.path);
        }
        prompted_.erase(key);
        if (os.syntheticOnly)
            LogFormat(L"closed: %s (title-only hint, automation never confirmed it)", os.path.c_str());
        else if (promptCancelled)
            LogFormat(L"closed: %s (closed before the reminder was answered - record left unchanged)", os.path.c_str());
        else if (os.keepSavedWhileFirst != 0)
            LogFormat(L"closed: %s (saved page %d kept; deck never left slide 1)", os.path.c_str(), os.keepSavedWhileFirst);
        else
            LogFormat(L"closed: %s (last page %d/%d)", os.path.c_str(), os.page, os.total);
        it = live_.erase(it);
        forceSave = true;
    }

    // 2) New or updated documents.
    for (auto& kv : cur) {
        const std::wstring& key = kv.first;
        const host::LiveDoc& d = kv.second;
        auto it = live_.find(key);
        if (it == live_.end()) {
            OpenState os;
            os.path = d.path;
            os.total = d.total;
            os.presenting = d.presenting;
            os.syntheticOnly = d.synthetic;
            // A title-hint entry carries no page: the deck was only recognised
            // from its window title, so the page stays unknown until a real scan
            // reads it. Never assume slide 1 here - writing that guess into
            // resume.json is what erased saved pages around start-up.
            if (d.pageKnown) {
                os.page = d.page;
                os.pageKnown = true;
            }
            // Documents already open when the tool starts are adopted silently.
            // A title hint only counts as "already open" when its window was
            // already visible on the first poll; a title that appears later
            // belongs to a deck opened after start-up, which gets the normal
            // reminder flow even before the first real scan has finished.
            const bool alreadyOpenAtStart =
                !seeded_ && (!d.synthetic || startupTitles_.count(ToLowerInvariant(FileNameOf(d.path))) > 0);
            os.startupAdopt = alreadyOpenAtStart && d.synthetic;
            live_.emplace(key, os);
            if (alreadyOpenAtStart) {
                if (os.pageKnown) {
                    store_.Set(os.path, os.page, os.total);
                    store_.Touch(os.path);
                    LogFormat(L"adopted: %s (page %d/%d)", os.path.c_str(), os.page, os.total);
                } else {
                    LogFormat(L"adopted (title hint, page pending): %s", os.path.c_str());
                }
                continue;
            }
            if (d.synthetic) LogFormat(L"title hint: %s (automation not ready yet)", d.path.c_str());
            if (os.pageKnown)
                LogFormat(L"opened: %s (page %d/%d)", os.path.c_str(), os.page, os.total);
            else
                LogFormat(L"opened: %s (page unknown, %d slide(s) on record)", os.path.c_str(), os.total);
            const DocRecord* rec = store_.Find(d.path);
            if (rec && !prompted_.count(key)) {
                int target = rec->page;
                if (d.total > 0 && target > d.total) target = d.total;
                if (target > 1) {
                    Candidate cand;
                    cand.path = d.path;
                    cand.savedPage = target;
                    cand.totalAtOpen = d.total;
                    pending_[key] = cand;
                    queue_.push_back(key);
                    LogFormat(L"resume candidate: %s saved=%d target=%d", d.path.c_str(), rec->page, target);
                }
            }
            continue;
        }

        OpenState& os = it->second;
        if (d.synthetic) continue;  // presence-only hint: never overwrite real readings
        const bool wasSynthetic = os.syntheticOnly;
        os.syntheticOnly = false;
        os.path = d.path;
        os.total = d.total;
        os.presenting = d.presenting;
        if (d.pageKnown) {
            if (os.keepSavedWhileFirst != 0 && d.page > 1) os.keepSavedWhileFirst = 0;  // deck moved on: track normally again
            if (os.holdPage != 0) {
                // After "start over" the deck may briefly (or, when the jump was not
                // applied, permanently) keep reporting the old page. Ignore exactly
                // that page until the deck shows any other slide.
                if (d.page != os.holdPage) {
                    os.holdPage = 0;
                    os.page = d.page;
                    os.pageKnown = true;
                }
            } else {
                os.page = d.page;
                os.pageKnown = true;
            }
        }
        const bool awaiting = pending_.count(key) > 0 || activeKey_ == key || (jump_ && jump_->key == key);
        if (!awaiting && os.holdPage == 0 && os.keepSavedWhileFirst == 0 && os.pageKnown && os.page >= 1) {
            if (store_.Set(os.path, os.page, os.total)) forceSave = true;
            if (wasSynthetic && os.startupAdopt) {
                // A deck adopted from a start-up title hint has just been
                // confirmed by automation: record its real page and recency.
                os.startupAdopt = false;
                store_.Touch(os.path);
                LogFormat(L"adopted: %s (page %d/%d)", os.path.c_str(), os.page, os.total);
            }
        }
    }

    if (!seeded_ && !fromTitleHint) {
        seeded_ = true;
        LogFormat(L"initial scan done: %zu open presentation(s)", live_.size());
    }

    TryStartNextPrompt();

    if (lastTipCount_ != store_.Count()) UpdateTrayTip();
    store_.Save(forceSave);
    SyncSettingsRecords();
}

void App::TryStartNextPrompt() {
    if (!activeKey_.empty() || jump_) return;
    while (!queue_.empty()) {
        std::wstring key = queue_.front();
        queue_.erase(queue_.begin());
        if (pending_.find(key) == pending_.end()) continue;
        if (live_.find(key) == live_.end()) {
            pending_.erase(key);
            continue;
        }
        StartPrompt(key);
        if (!activeKey_.empty()) return;
    }
}

void App::StartPrompt(const std::wstring& key) {
    auto pit = pending_.find(key);
    if (pit == pending_.end()) return;
    Candidate cand = pit->second;

    PromptInfo info;
    info.fileName = FileNameOf(cand.path);
    info.page = cand.savedPage;
    info.total = cand.totalAtOpen;
    info.timeoutSeconds = settings_.timeoutSeconds;
    info.touchLayout = UseTouchLayout(settings_);
    auto lit = live_.find(key);
    if (lit != live_.end() && lit->second.total > 0) info.total = lit->second.total;

    activeKey_ = key;
    if (info.timeoutSeconds > 0)
        LogFormat(L"prompt: %s -> page %d / %d (timeout %ds, %s layout, no-activate)", cand.path.c_str(), info.page, info.total,
                  info.timeoutSeconds, info.touchLayout ? L"touch" : L"compact");
    else
        LogFormat(L"prompt: %s -> page %d / %d (never auto-dismiss, %s layout, no-activate)", cand.path.c_str(), info.page, info.total,
                  info.touchLayout ? L"touch" : L"compact");
    if (settings_.sound) MessageBeep(MB_OK);
    const bool ok = prompt_.Show(hInst_, info, [this, key](PromptResult r) { OnPromptDecided(key, r); });
    if (!ok) {
        activeKey_.clear();
        pending_.erase(key);
        Log(L"prompt window failed to show");
    }
}

void App::OnPromptDecided(const std::wstring& key, PromptResult result) {
    if (activeKey_ != key) return;
    activeKey_.clear();

    auto pit = pending_.find(key);
    if (pit == pending_.end()) {
        TryStartNextPrompt();
        return;
    }
    Candidate cand = pit->second;
    pending_.erase(key);
    prompted_.insert(key);

    auto lit = live_.find(key);
    const int liveTotal = (lit != live_.end()) ? lit->second.total : 0;
    const int total = liveTotal > 0 ? liveTotal : cand.totalAtOpen;

    if (result == PromptResult::AutoSkip) {
        // Countdown ran out or the card was closed without a choice: dismiss the
        // reminder only. The saved page and the deck stay untouched; a reminder
        // nobody answered must never reset the record to page 1 (that silently
        // destroyed records and is why some decks stopped being offered at all).
        LogFormat(L"prompt dismissed without choice (record kept at page %d): %s", cand.savedPage, cand.path.c_str());
        if (lit != live_.end()) lit->second.keepSavedWhileFirst = cand.savedPage;
        TryStartNextPrompt();
        return;
    }

    if (result == PromptResult::JumpBack) {
        // Explicit choice by the user: bring the deck forward together with the jump.
        store_.Set(cand.path, cand.savedPage, total);
        store_.Touch(cand.path);
        store_.Save(true);
        PendingJump pj;
        pj.key = key;
        pj.path = cand.path;
        pj.targetPage = cand.savedPage;
        pj.activate = true;
        pj.jumpBack = true;
        pj.total = total;
        pj.attempts = 0;
        pj.deadline = GetTickCount64() + kJumpRetryWindowMs;
        jump_ = std::move(pj);
        UpdateTrayTip();
        SyncSettingsRecords();
        OnPollTimer();  // dispatch now if automation is currently safe
        return;
    }

    // "Start over" (explicit tap): the user asked for page 1, so reset the record
    // and move the deck there. A tap is an explicit user choice, so it may also
    // bring the presentation window to the front.
    const bool byUser = (result == PromptResult::StartOver);
    bool needJump = false;
    int observed = 0;
    if (lit != live_.end()) {
        observed = lit->second.pageKnown ? lit->second.page : 0;
        const bool alreadyFirst = lit->second.pageKnown && lit->second.page == 1;
        needJump = !alreadyFirst;
    }
    store_.Set(cand.path, 1, total);
    store_.Touch(cand.path);
    store_.Save(true);
    if (!needJump) {
        if (lit != live_.end()) {
            lit->second.page = 1;
            lit->second.pageKnown = true;
            lit->second.holdPage = 0;
        }
        LogFormat(L"%s: %s (record reset to page 1)", byUser ? L"start over" : L"auto-skip", cand.path.c_str());
        UpdateTrayTip();
        SyncSettingsRecords();
        TryStartNextPrompt();
        return;
    }
    PendingJump pj;
    pj.key = key;
    pj.path = cand.path;
    pj.targetPage = 1;
    pj.activate = byUser;
    pj.jumpBack = false;
    pj.byUser = byUser;
    pj.total = total;
    pj.observed = observed;
    pj.savedPage = cand.savedPage;
    pj.attempts = 0;
    pj.deadline = GetTickCount64() + kJumpRetryWindowMs;
    jump_ = std::move(pj);
    UpdateTrayTip();
    SyncSettingsRecords();
    OnPollTimer();  // dispatch now if automation is currently safe
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    App app;
    std::wstring cmd = lpCmdLine ? lpCmdLine : L"";
    return app.Run(hInstance, cmd);
}
