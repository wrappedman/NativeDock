#include "common/WinCompat.h"
#include "process/ProcessMonitor.h"
#include "shortcut/ShortcutManager.h"
#include "util/Platform.h"
#include "util/StringUtils.h"
#include "util/Logger.h"

#include <tlhelp32.h>
#include <algorithm>
#include <set>
#include <utility>

namespace NativeDock {

namespace {

bool IsShellChromeClass(const std::wstring& cls) {
    static const wchar_t* kExact[] = {
        L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
        L"Shell_ExitWindowsDialog", L"Shell_RestartManagerDialog", L"Button", L"MozillaDropShadowWindowClass",
    };
    for (const wchar_t* c : kExact) {
        if (cls == c) return true;
    }
    return IStartsWith(cls, L"Shell_") || IStartsWith(cls, L"NativeMoonshine") || IStartsWith(cls, L"Xaml_WindowedPopupClass");
}

bool IsIgnorableProcess(const std::wstring& exeName) {
    static const wchar_t* kSkip[] = {
        L"textinputhost.exe", L"searchhost.exe", L"shellexperiencehost.exe", L"startmenuexperiencehost.exe",
        L"widgets.exe", L"lockapp.exe", L"logonui.exe", L"dwm.exe", L"csrss.exe", L"winlogon.exe",
        L"fontdrvhost.exe", L"sihost.exe", L"taskhostw.exe", L"runtimebroker.exe",
        L"applicationframehost.exe", L"nativedock.exe",
    };
    for (const wchar_t* s : kSkip) {
        if (exeName == s) return true;
    }
    return false;
}

struct EnumContext {
    ProcessMonitor* self;
    std::unordered_map<DWORD, RunningApp> found;
};

struct ChildContext {
    DWORD framePid;
    DWORD foundPid = 0;
};

} // namespace

std::wstring ProcessMonitor::PackageFamilyFromPath(const std::wstring& exePath) {
    // C:\Program Files\WindowsApps\Microsoft.WindowsCalculator_11.2309_x64__8wekyb3d8bbwe\Calculator.exe
    std::wstring dir = GetDirectory(exePath);
    std::wstring pkg = GetFileName(dir);
    if (pkg.empty()) return {};
    // Strip "_<version>_<arch>" (the last two underscore-separated tokens).
    size_t p1 = pkg.rfind(L'_');
    if (p1 == std::wstring::npos) return {};
    size_t p2 = pkg.rfind(L'_', p1 - 1);
    if (p2 == std::wstring::npos) return {};
    return pkg.substr(0, p2);
}

void ProcessMonitor::Refresh() {
    // 1. Snapshot of all processes (names).
    m_procs.clear();
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snapshot, &pe)) {
            do {
                m_procs[pe.th32ProcessID] = { ToLower(pe.szExeFile) };
            } while (Process32NextW(snapshot, &pe));
        }
        CloseHandle(snapshot);
    }

    // 2. Applications owning visible top-level windows.
    BuildApps();
}

BOOL CALLBACK ProcessMonitor::EnumChildProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<ChildContext*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0 && pid != ctx->framePid) {
        ctx->foundPid = pid;
        return FALSE;  // stop
    }
    return TRUE;
}

BOOL CALLBACK ProcessMonitor::EnumWindowsProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumContext*>(lParam);
    ProcessMonitor* self = ctx->self;

    if (!IsWindowVisible(hwnd)) return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
    if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    if (Platform::IsCloaked(hwnd)) return TRUE;

    const std::wstring cls = Platform::ClassNameOf(hwnd);
    if (IsShellChromeClass(cls)) return TRUE;

    wchar_t title[512]{};
    if (GetWindowTextW(hwnd, title, 512) == 0 || title[0] == L'\0') return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return TRUE;

    std::wstring exeName;
    auto it = self->m_procs.find(pid);
    if (it != self->m_procs.end()) exeName = it->second.name;
    if (exeName.empty()) {
        std::wstring path = Platform::ExePathFromPid(pid);
        exeName = ToLower(GetFileName(path));
    }

    // UWP: the visible frame belongs to ApplicationFrameHost; the real app is a CoreWindow child.
    if (exeName == L"applicationframehost.exe") {
        ChildContext cc{ pid, 0 };
        EnumChildWindows(hwnd, EnumChildProc, reinterpret_cast<LPARAM>(&cc));
        if (cc.foundPid == 0) return TRUE;  // placeholder frame without content
        pid = cc.foundPid;
        exeName.clear();
        auto it2 = self->m_procs.find(pid);
        if (it2 != self->m_procs.end()) exeName = it2->second.name;
        if (exeName.empty()) {
            exeName = ToLower(GetFileName(Platform::ExePathFromPid(pid)));
        }
    }

    if (exeName.empty() || IsIgnorableProcess(exeName)) return TRUE;

    // Explorer: only real file-browser windows count (not the desktop / control panel hosts).
    if (exeName == L"explorer.exe" && cls != L"CabinetWClass" && cls != L"ExploreClass") return TRUE;

    RunningApp& app = ctx->found[pid];
    app.pid = pid;
    app.exeName = exeName;
    app.windows.push_back({ hwnd, title });
    return TRUE;
}

void ProcessMonitor::BuildApps() {
    EnumContext ctx{ this, {} };
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&ctx));

    // Preserve the previous order so icons do not jump around between refreshes.
    std::vector<DWORD> order;
    order.reserve(m_apps.size());
    for (const auto& a : m_apps) order.push_back(a.pid);

    std::vector<RunningApp> apps;
    apps.reserve(ctx.found.size());
    for (auto& kv : ctx.found) {
        RunningApp& app = kv.second;
        app.exePath = Platform::ExePathFromPid(app.pid);
        if (app.exePath.empty()) {
            // Reconstruct from the snapshot name when the path is inaccessible.
            app.exePath = app.exeName;
        }
        std::wstring lowerPath = ToLower(app.exePath);
        app.isStoreApp = lowerPath.find(L"\\windowsapps\\") != std::wstring::npos;
        app.packageFamily = app.isStoreApp ? PackageFamilyFromPath(app.exePath) : std::wstring();
        app.displayName = Platform::FileDescription(app.exePath);
        if (app.displayName.empty()) app.displayName = GetFileNameWithoutExt(app.exePath);
        // Long descriptions ("Google Chrome") are fine; trim crazy ones.
        if (app.displayName.size() > 64) app.displayName.resize(64);
        apps.push_back(std::move(app));
    }

    auto rank = [&](const RunningApp& a) -> size_t {
        for (size_t i = 0; i < order.size(); ++i) if (order[i] == a.pid) return i;
        return order.size();
    };
    std::stable_sort(apps.begin(), apps.end(), [&](const RunningApp& a, const RunningApp& b) {
        size_t ra = rank(a), rb = rank(b);
        if (ra != rb) return ra < rb;
        return _wcsicmp(a.displayName.c_str(), b.displayName.c_str()) < 0;
    });

    m_apps = std::move(apps);
}

bool ProcessMonitor::IsExeRunning(const std::wstring& exePath) const {
    std::wstring name = ToLower(GetFileName(exePath));
    if (name.empty()) return false;
    for (const auto& kv : m_procs) {
        if (kv.second.name == name) return true;
    }
    return false;
}

int ProcessMonitor::FindAppForItem(const DockItemConfig& item) const {
    if (item.isSeparator || item.targetPath.empty()) return -1;
    TargetInfo t = ClassifyTarget(item.targetPath);

    for (size_t i = 0; i < m_apps.size(); ++i) {
        const RunningApp& app = m_apps[i];
        switch (t.kind) {
        case TargetKind::File: {
            std::wstring targetName = ToLower(GetFileName(t.data));
            if (app.exeName == targetName) return static_cast<int>(i);
            if (!app.exePath.empty() && IEquals(NormalizePath(app.exePath), NormalizePath(t.data))) return static_cast<int>(i);
            break;
        }
        case TargetKind::StoreApp: {
            size_t bang = t.data.find(L'!');
            std::wstring family = (bang == std::wstring::npos) ? t.data : t.data.substr(0, bang);
            if (app.isStoreApp && IEquals(app.packageFamily, family)) return static_cast<int>(i);
            break;
        }
        case TargetKind::Uri: {
            std::wstring proc = ProcessNameForUri(t.data);
            if (!proc.empty() && app.exeName == proc) return static_cast<int>(i);
            break;
        }
        default:
            break;
        }
    }
    return -1;
}

bool ProcessMonitor::IsItemRunning(const DockItemConfig& item) const {
    if (FindAppForItem(item) >= 0) return true;
    if (item.isSeparator || item.targetPath.empty()) return false;
    TargetInfo t = ClassifyTarget(item.targetPath);
    switch (t.kind) {
    case TargetKind::File:
        return IsExeRunning(t.data);
    case TargetKind::Uri: {
        std::wstring proc = ProcessNameForUri(t.data);
        if (proc.empty()) return false;
        for (const auto& kv : m_procs) if (kv.second.name == proc) return true;
        return false;
    }
    default:
        return false;
    }
}

} // namespace NativeDock
