// wps_host.cpp
#include "wps_host.h"

#include "com_late.h"
#include "util.h"

#include <objbase.h>
#include <oleauto.h>
#include <tlhelp32.h>
#include <winternl.h>

#include <algorithm>
#include <map>
#include <vector>

namespace host {
namespace {

using com::Object;
using com::Ref;
using com::Variant;

struct RotDoc {
    Object obj;        // dispatch object registered in the ROT
    std::wstring path; // FullName
};

// Returns the running WPS / PowerPoint application object (if any). This only
// looks up the class object in the ROT; it does not start the application.
Ref<IDispatch> GetActivePresentationApp() {
    static const wchar_t* const kProgIds[] = {L"KWPP.Application", L"PowerPoint.Application"};
    for (const wchar_t* progId : kProgIds) {
        CLSID clsid{};
        if (FAILED(CLSIDFromProgID(progId, &clsid))) continue;
        Ref<IUnknown> unk;
        if (FAILED(GetActiveObject(clsid, nullptr, unk.Put())) || !unk) continue;
        Ref<IDispatch> disp;
        if (SUCCEEDED(unk->QueryInterface(IID_IDispatch, reinterpret_cast<void**>(disp.Put()))) && disp) return disp;
    }
    return Ref<IDispatch>();
}

// Adds documents from the application's Presentations collection that are not
// in `docs` yet. WPS normally registers every open deck in the ROT under its
// file path, but when the deck's load is interrupted by one of WPS's own modal
// dialogs (observed with the "以下只读嵌入字体未加载" prompt on 12.1.0.29690), the
// deck is never registered under its path even after the dialog is dismissed:
// the ROT then only holds the two "!{GUID}" class objects. Such a deck is still
// listed in Application.Presentations, so it can be reached through the
// application object.
void AppendApplicationPresentations(std::vector<RotDoc>& docs, int* incomplete) {
    Ref<IDispatch> disp = GetActivePresentationApp();
    if (!disp) return;
    Object app(disp.Get(), true);
    Object presentations;
    long count = 0;
    if (!app.Get(L"Presentations", presentations) || !presentations.Get(L"Count", count) || count <= 0) return;
    if (count > 200) count = 200;
    for (long i = 1; i <= count; ++i) {
        Object p;
        if (!presentations.CallGet(L"Item", {Variant::Int(i)}, p)) {
            if (incomplete) ++*incomplete;
            continue;
        }
        std::wstring full;
        if (!p.Get(L"FullName", full) || full.empty()) {
            // The application lists a presentation whose path is unavailable
            // right now (e.g. blocked by WPS's own modal dialog).
            if (incomplete) ++*incomplete;
            continue;
        }
        if (!LooksLikeDocumentPath(full)) continue;  // unsaved presentation ("演示文稿1")
        const std::wstring key = NormalizeDocKey(full);
        bool known = false;
        for (const auto& d : docs) {
            if (NormalizeDocKey(d.path) == key) {
                known = true;
                break;
            }
        }
        if (known) continue;
        RotDoc rd;
        rd.obj = std::move(p);
        rd.path = std::move(full);
        docs.push_back(std::move(rd));
    }
}

// --- Open file handles of WPS / PowerPoint processes ------------------------
// While a deck is still loading or WPS is blocked by a modal dialog, the deck
// has no path moniker in the ROT yet. The file itself is already open inside
// the WPS process, so the full path can be recovered from that process's open
// handles without calling into WPS at all.

struct SysHandleEntry {
    PVOID Object;
    ULONG_PTR UniqueProcessId;
    ULONG_PTR HandleValue;
    ULONG GrantedAccess;
    USHORT CreatorBackTraceIndex;
    USHORT ObjectTypeIndex;
    ULONG HandleAttributes;
    ULONG Reserved;
};
struct SysHandleInfo {
    ULONG_PTR NumberOfHandles;
    ULONG_PTR Reserved;
    SysHandleEntry Handles[1];
};

using NtQuerySystemInformationFn = NTSTATUS(NTAPI*)(ULONG, PVOID, ULONG, PULONG);

constexpr ULONG kSystemExtendedHandleInformation = 64;

std::vector<BYTE> QuerySystemHandleSnapshot() {
    auto fn = reinterpret_cast<NtQuerySystemInformationFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    if (!fn) return {};
    std::vector<BYTE> buf(1u << 20);
    for (int attempt = 0; attempt < 8; ++attempt) {
        ULONG needed = 0;
        const NTSTATUS st = fn(kSystemExtendedHandleInformation, buf.data(), static_cast<ULONG>(buf.size()), &needed);
        if (st == static_cast<NTSTATUS>(0xC0000004L)) {  // STATUS_INFO_LENGTH_MISMATCH
            buf.resize(buf.size() * 2);
            continue;
        }
        if (st < 0) return {};
        return buf;
    }
    return {};
}

std::vector<DWORD> ProcessIdsNamed(const wchar_t* exeName) {
    std::vector<DWORD> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName) == 0) out.push_back(pe.th32ProcessID);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return out;
}

void CollectOpenFilesOfProcess(DWORD pid, const SysHandleInfo* info, std::vector<std::wstring>& out) {
    HANDLE hp = OpenProcess(PROCESS_DUP_HANDLE, FALSE, pid);
    if (!hp) return;
    for (size_t i = 0; i < info->NumberOfHandles; ++i) {
        const SysHandleEntry& e = info->Handles[i];
        if (e.UniqueProcessId != static_cast<ULONG_PTR>(pid)) continue;
        HANDLE dup = nullptr;
        if (!DuplicateHandle(hp, reinterpret_cast<HANDLE>(e.HandleValue), GetCurrentProcess(), &dup, 0, FALSE,
                             DUPLICATE_SAME_ACCESS))
            continue;
        wchar_t buf[1024];
        const DWORD len = GetFinalPathNameByHandleW(dup, buf, static_cast<DWORD>(_countof(buf)), FILE_NAME_NORMALIZED);
        CloseHandle(dup);
        if (len == 0 || len >= _countof(buf)) continue;  // not a file handle
        std::wstring path(buf, len);
        if (path.rfind(L"\\\\?\\UNC\\", 0) == 0)
            path = L"\\\\" + path.substr(8);
        else if (path.rfind(L"\\\\?\\", 0) == 0)
            path = path.substr(4);
        if (!path.empty()) out.push_back(std::move(path));
    }
    CloseHandle(hp);
}

// Enumerates ROT entries that expose a readable FullName pointing at a real
// document. Only the cheap FullName property is touched here: calling Slides /
// Windows on every ROT object is both wasteful and dangerous while WPS is still
// loading a document. Callers validate that the object really is a presentation
// and, for JumpToPage, match the path before touching anything else.
std::vector<RotDoc> EnumPresentationObjects(int* rotEntries, int* incomplete) {
    std::vector<RotDoc> out;
    Ref<IRunningObjectTable> rot;
    if (FAILED(GetRunningObjectTable(0, rot.Put()))) return out;
    Ref<IEnumMoniker> en;
    if (FAILED(rot->EnumRunning(en.Put()))) return out;
    for (;;) {
        Ref<IMoniker> mon;
        ULONG fetched = 0;
        if (en->Next(1, mon.Put(), &fetched) != S_OK || fetched == 0) break;
        if (rotEntries) (*rotEntries)++;

        Ref<IUnknown> unk;
        if (FAILED(rot->GetObject(mon.Get(), unk.Put())) || !unk) continue;
        Ref<IDispatch> disp;
        if (FAILED(unk->QueryInterface(IID_IDispatch, reinterpret_cast<void**>(disp.Put())))) continue;

        Object obj(disp.Get(), true);
        std::wstring full;
        if (!obj.Get(L"FullName", full) || full.empty()) continue;
        if (!LooksLikeDocumentPath(full)) continue;  // unsaved presentation ("演示文稿1") has no file to remember

        RotDoc doc;
        doc.obj = std::move(obj);
        doc.path = std::move(full);
        out.push_back(std::move(doc));
    }
    AppendApplicationPresentations(out, incomplete);
    return out;
}

long ReadEditSlideIndex(const Object& pres) {
    Object windows, win, view, slide;
    long count = 0;
    long index = -1;
    if (!pres.Get(L"Windows", windows) || !windows.Get(L"Count", count) || count <= 0) return -1;
    if (!windows.CallGet(L"Item", {Variant::Int(1)}, win)) return -1;
    if (!win.Get(L"View", view)) return -1;
    if (!view.Get(L"Slide", slide)) return -1;
    if (!slide.Get(L"SlideIndex", index)) return -1;
    return index;
}

bool HasPresentationExt(const std::wstring& path) {
    const size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    const std::wstring ext = ToLowerInvariant(path.substr(dot));
    return ext == L".ppt" || ext == L".pptx" || ext == L".pps" || ext == L".ppsx" || ext == L".pot" || ext == L".potx" ||
           ext == L".dps" || ext == L".dpsx" || ext == L".dpt" || ext == L".dptx";
}

}  // namespace

std::vector<std::wstring> EnumRotDocumentPaths() {
    std::vector<std::wstring> out;
    Ref<IRunningObjectTable> rot;
    if (FAILED(GetRunningObjectTable(0, rot.Put())) || !rot) return out;
    Ref<IEnumMoniker> en;
    if (FAILED(rot->EnumRunning(en.Put())) || !en) return out;
    Ref<IBindCtx> bc;
    CreateBindCtx(0, bc.Put());
    for (;;) {
        Ref<IMoniker> mon;
        ULONG fetched = 0;
        if (en->Next(1, mon.Put(), &fetched) != S_OK || fetched == 0) break;
        LPOLESTR dn = nullptr;
        if (SUCCEEDED(mon->GetDisplayName(bc ? bc.Get() : nullptr, nullptr, &dn)) && dn) {
            std::wstring s = dn;
            CoTaskMemFree(dn);
            if (!s.empty() && s[0] != L'!' && LooksLikeDocumentPath(s) && HasPresentationExt(s)) out.push_back(std::move(s));
        }
    }
    return out;
}

std::vector<std::wstring> EnumOpenPresentationFilePaths() {
    std::vector<std::wstring> out;
    std::vector<DWORD> pids = ProcessIdsNamed(L"wpp.exe");
    for (DWORD pid : ProcessIdsNamed(L"POWERPNT.EXE")) pids.push_back(pid);
    if (pids.empty()) return out;

    const std::vector<BYTE> snap = QuerySystemHandleSnapshot();
    if (snap.size() < sizeof(SysHandleInfo)) return out;
    const auto* info = reinterpret_cast<const SysHandleInfo*>(snap.data());
    if (info->NumberOfHandles == 0) return out;

    std::vector<std::wstring> files;
    for (DWORD pid : pids) CollectOpenFilesOfProcess(pid, info, files);
    for (auto& f : files) {
        const std::wstring name = FileNameOf(f);
        if (name.empty() || name[0] == L'~') continue;  // "~$deck.pptx" is WPS's lock file
        if (!HasPresentationExt(f)) continue;
        const std::wstring key = NormalizeDocKey(f);
        bool dup = false;
        for (const auto& o : out) {
            if (NormalizeDocKey(o) == key) {
                dup = true;
                break;
            }
        }
        if (!dup) out.push_back(std::move(f));
    }
    return out;
}

ScanResult ScanOpenDocuments() {
    ScanResult result;
    auto docs = EnumPresentationObjects(&result.rotEntries, &result.incomplete);
    std::map<std::wstring, LiveDoc> byKey;
    for (auto& rd : docs) {
        LiveDoc d;
        d.path = rd.path;
        Object slides;
        long total = 0;
        // Requiring Slides.Count also filters non-presentation objects (e.g. Word).
        if (!rd.obj.Get(L"Slides", slides) || !slides.Get(L"Count", total) || total <= 0) continue;
        d.total = static_cast<int>(total);

        Object ssw;
        bool presenting = rd.obj.Get(L"SlideShowWindow", ssw) && static_cast<bool>(ssw);
        d.presenting = presenting;

        long page = -1;
        if (presenting) {
            Object sv;
            long pos = -1;
            if (ssw.Get(L"View", sv) && sv.Get(L"CurrentShowPosition", pos) && pos >= 1) page = pos;
        }
        if (page < 1) {
            long idx = ReadEditSlideIndex(rd.obj);
            if (idx >= 1) page = idx;
        }
        if (page >= 1) {
            if (d.total > 0 && page > d.total) page = d.total;
            d.page = static_cast<int>(page);
            d.pageKnown = true;
        }

        std::wstring key = NormalizeDocKey(d.path);
        auto it = byKey.find(key);
        if (it == byKey.end()) {
            byKey.emplace(std::move(key), std::move(d));
        } else if (!it->second.pageKnown && d.pageKnown) {
            it->second = std::move(d);
        }
    }
    result.docs.reserve(byKey.size());
    for (auto& kv : byKey) result.docs.push_back(std::move(kv.second));
    return result;
}

JumpStatus JumpToPage(const std::wstring& path, int page, bool activate) {
    if (page < 1) return JumpStatus::BadPage;
    const std::wstring key = NormalizeDocKey(path);

    auto docs = EnumPresentationObjects(nullptr, nullptr);
    for (auto& rd : docs) {
        if (NormalizeDocKey(rd.path) != key) continue;

        long total = 0;
        Object slides;
        if (rd.obj.Get(L"Slides", slides)) slides.Get(L"Count", total);
        if (total > 0 && page > total) page = static_cast<int>(total);

        // Slide show mode: SlideShowWindow.View.GotoSlide.
        Object ssw;
        if (rd.obj.Get(L"SlideShowWindow", ssw) && ssw) {
            Object sv;
            if (ssw.Get(L"View", sv)) {
                sv.Call(L"GotoSlide", {Variant::Int(page)});
                long pos = -1;
                if (sv.Get(L"CurrentShowPosition", pos) && pos == page) return JumpStatus::Ok;
            }
        }

        // Edit mode: Window.View.GotoSlide, with View.Slide fallback.
        Object windows, win, view;
        long count = 0;
        if (!rd.obj.Get(L"Windows", windows) || !windows.Get(L"Count", count) || count <= 0) return JumpStatus::Failed;
        if (!windows.CallGet(L"Item", {Variant::Int(1)}, win)) return JumpStatus::Failed;
        if (activate) win.Call(L"Activate", {});
        if (!win.Get(L"View", view)) return JumpStatus::Failed;

        if (view.Call(L"GotoSlide", {Variant::Int(page)}) && ReadEditSlideIndex(rd.obj) == page) return JumpStatus::Ok;

        Object slide;
        if (rd.obj.Get(L"Slides", slides) && slides.CallGet(L"Item", {Variant::Int(page)}, slide)) {
            if (view.Set(L"Slide", Variant::FromDispatch(slide.dispatch())) && ReadEditSlideIndex(rd.obj) == page) return JumpStatus::Ok;
        }
        return JumpStatus::Failed;
    }
    return JumpStatus::NotFound;
}

}  // namespace host
