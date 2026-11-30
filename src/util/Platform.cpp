#include "common/WinCompat.h"
#include "util/Platform.h"
#include "util/StringUtils.h"
#include "util/Logger.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <winver.h>
#include <algorithm>
#include <iterator>
#include <mutex>
#include <unordered_map>

namespace NativeDock::Platform {

namespace {

void ForEachTaskbarWindow(void (*fn)(HWND, bool), bool arg) {
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (tray) fn(tray, arg);
    HWND secondary = nullptr;
    while ((secondary = FindWindowExW(nullptr, secondary, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) {
        fn(secondary, arg);
    }
}

void ApplyTaskbarVisibility(HWND hwnd, bool visible) {
    ShowWindow(hwnd, visible ? SW_SHOW : SW_HIDE);
}

std::wstring ReadRunValue() {
    std::wstring result;
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_QUERY_VALUE, &hKey) == ERROR_SUCCESS) {
        wchar_t buf[MAX_PATH * 2]{};
        DWORD size = sizeof(buf);
        if (RegQueryValueExW(hKey, L"NativeDock", nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &size) == ERROR_SUCCESS) {
            result = buf;
        }
        RegCloseKey(hKey);
    }
    return result;
}

std::wstring QueryFileDescription(const std::wstring& path) {
    DWORD handle = 0;
    DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (size == 0) return {};
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return {};

    struct LangCodePage { WORD language; WORD codePage; };
    LangCodePage* translation = nullptr;
    UINT count = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<LPVOID*>(&translation), &count) || count == 0) {
        return {};
    }
    wchar_t subKey[128];
    swprintf(subKey, 128, L"\\StringFileInfo\\%04x%04x\\FileDescription",
             static_cast<unsigned>(translation[0].language), static_cast<unsigned>(translation[0].codePage));
    LPWSTR desc = nullptr;
    UINT descLen = 0;
    if (VerQueryValueW(data.data(), subKey, reinterpret_cast<LPVOID*>(&desc), &descLen) && desc && descLen > 0) {
        return std::wstring(desc);
    }
    return {};
}

BOOL CALLBACK CloseWndProc(HWND hwnd, LPARAM lParam) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == static_cast<DWORD>(lParam)) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
    return TRUE;
}

struct EnumCtx {
    DWORD pid;
    std::vector<HWND>* out;
};

BOOL CALLBACK CollectWndProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ctx->pid) ctx->out->push_back(hwnd);
    return TRUE;
}

void SendKey(WORD vk, bool extended) {
    INPUT inputs[2]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[0].ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    if (extended) inputs[0].ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    inputs[1] = inputs[0];
    inputs[1].ki.dwFlags |= KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

void SendChord(WORD modifier, bool modifierExtended, WORD key, bool keyExtended) {
    INPUT inputs[4]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = modifier;
    if (modifierExtended) inputs[0].ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = key;
    if (keyExtended) inputs[1].ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    inputs[2] = inputs[1];
    inputs[2].ki.dwFlags |= KEYEVENTF_KEYUP;
    inputs[3] = inputs[0];
    inputs[3].ki.dwFlags |= KEYEVENTF_KEYUP;
    SendInput(4, inputs, sizeof(INPUT));
}

} // namespace

// ---------------------------------------------------------------------------
// Taskbar
// ---------------------------------------------------------------------------
void SetTaskbarsVisible(bool visible) {
    ForEachTaskbarWindow(&ApplyTaskbarVisibility, visible);
}

// ---------------------------------------------------------------------------
// Windows
// ---------------------------------------------------------------------------
bool ActivateWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;

    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
    } else if (!IsWindowVisible(hwnd)) {
        ShowWindow(hwnd, SW_SHOW);
    }

    HWND foreground = GetForegroundWindow();
    DWORD fgThread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    DWORD myThread = GetCurrentThreadId();
    bool attached = false;
    if (fgThread && fgThread != myThread) {
        attached = AttachThreadInput(myThread, fgThread, TRUE) != FALSE;
    }

    BOOL ok = SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
    if (!ok) {
        // Retry — the attach above usually grants us the right on the second try.
        ok = SetForegroundWindow(hwnd);
    }

    if (attached) {
        AttachThreadInput(myThread, fgThread, FALSE);
    }
    return ok != FALSE;
}

void BringToForeground(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    // WS_EX_NOACTIVATE windows refuse activation; lift the style while we take the foreground
    // (needed so popup menus shown for the dock dismiss when the user clicks elsewhere).
    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const bool noActivate = (ex & WS_EX_NOACTIVATE) != 0;
    if (noActivate) SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex & ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE));
    HWND foreground = GetForegroundWindow();
    DWORD fgThread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    const DWORD myThread = GetCurrentThreadId();
    bool attached = false;
    if (fgThread && fgThread != myThread) {
        attached = AttachThreadInput(myThread, fgThread, TRUE) != FALSE;
    }
    SetForegroundWindow(hwnd);
    if (attached) AttachThreadInput(myThread, fgThread, FALSE);
    if (noActivate) SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
}

void CloseProcessWindows(DWORD pid) {
    EnumWindows(CloseWndProc, static_cast<LPARAM>(pid));
}

std::vector<HWND> TopLevelWindowsOfProcess(DWORD pid) {
    std::vector<HWND> out;
    EnumCtx ctx{ pid, &out };
    EnumWindows(CollectWndProc, reinterpret_cast<LPARAM>(&ctx));
    return out;
}

std::wstring ClassNameOf(HWND hwnd) {
    wchar_t buf[256]{};
    int n = GetClassNameW(hwnd, buf, 256);
    return std::wstring(buf, static_cast<size_t>(n > 0 ? n : 0));
}

bool IsCloaked(HWND hwnd) {
    int cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return cloaked != 0;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Processes
// ---------------------------------------------------------------------------
std::wstring ExePathFromPid(DWORD pid) {
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return {};
    wchar_t buf[MAX_PATH * 2]{};
    DWORD size = static_cast<DWORD>(std::size(buf));
    std::wstring result;
    if (QueryFullProcessImageNameW(proc, 0, buf, &size) && size > 0) {
        result.assign(buf, size);
    }
    CloseHandle(proc);
    return result;
}

std::wstring FileDescription(const std::wstring& exePath) {
    static std::mutex m;
    static std::unordered_map<std::wstring, std::wstring> cache;
    std::lock_guard<std::mutex> lock(m);
    auto it = cache.find(exePath);
    if (it != cache.end()) return it->second;
    std::wstring desc = QueryFileDescription(exePath);
    // Trim
    size_t a = desc.find_first_not_of(L" \t\r\n");
    size_t b = desc.find_last_not_of(L" \t\r\n");
    desc = (a == std::wstring::npos) ? std::wstring() : desc.substr(a, b - a + 1);
    cache.emplace(exePath, desc);
    return desc;
}

// ---------------------------------------------------------------------------
// Shell
// ---------------------------------------------------------------------------
void OpenStartMenu() {
    SendKey(VK_LWIN, true);
}

void ToggleShowDesktop() {
    SendChord(VK_LWIN, true, 'D', false);
}

void ShowInFolder(const std::wstring& path) {
    std::wstring dir = GetDirectory(path);
    PIDLIST_ABSOLUTE pidlFolder = nullptr;
    PIDLIST_ABSOLUTE pidlItem = nullptr;
    if (FAILED(SHParseDisplayName(dir.c_str(), nullptr, &pidlFolder, 0, nullptr)) || !pidlFolder) {
        OpenFolder(dir);
        return;
    }
    if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &pidlItem, 0, nullptr)) && pidlItem) {
        PCUITEMID_CHILD child = ILFindLastID(pidlItem);
        if (child) {
            SHOpenFolderAndSelectItems(pidlFolder, 1, reinterpret_cast<PCUITEMID_CHILD_ARRAY>(&child), 0);
        }
        CoTaskMemFree(pidlItem);
    } else {
        SHOpenFolderAndSelectItems(pidlFolder, 0, nullptr, 0);
    }
    CoTaskMemFree(pidlFolder);
}

void OpenFolder(const std::wstring& dir) {
    if (dir.empty()) return;
    ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void OpenWithDefault(const std::wstring& path) {
    if (path.empty()) return;
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

bool SetStartWithWindows(bool enable) {
    HKEY hKey = nullptr;
    LSTATUS status = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey);
    if (status != ERROR_SUCCESS) return false;

    bool ok = true;
    if (enable) {
        wchar_t exePath[MAX_PATH * 2]{};
        DWORD n = GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(std::size(exePath)));
        if (n == 0) {
            ok = false;
        } else {
            // Quote the path — "C:\Program Files\..." would otherwise be mis-parsed.
            std::wstring value = L"\"" + std::wstring(exePath, n) + L"\"";
            status = RegSetValueExW(hKey, L"NativeDock", 0, REG_SZ,
                                    reinterpret_cast<const BYTE*>(value.c_str()),
                                    static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
            ok = (status == ERROR_SUCCESS);
        }
    } else {
        status = RegDeleteValueW(hKey, L"NativeDock");
        ok = (status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(hKey);
    return ok;
}

bool GetStartWithWindows() {
    return !ReadRunValue().empty();
}

// ---------------------------------------------------------------------------
// System state
// ---------------------------------------------------------------------------
bool SystemUsesLightTheme() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
        return value != 0;
    }
    return false;
}

std::wstring WindowsVersion() {
    // RtlGetVersion reports the real build (GetVersionEx would be subject to manifest lying).
    using RtlGetVersionFn = LONG (WINAPI*)(PRTL_OSVERSIONINFOW);
    const auto fn = reinterpret_cast<RtlGetVersionFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    RTL_OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (!fn || fn(&vi) != 0) return L"?";
    return std::to_wstring(vi.dwMajorVersion) + L"." + std::to_wstring(vi.dwMinorVersion) + L"." + std::to_wstring(vi.dwBuildNumber);
}

bool IsRemoteSession() {
    return GetSystemMetrics(SM_REMOTESESSION) != 0;
}

bool IsWindows11OrLater() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_QUERY_VALUE, &hKey) == ERROR_SUCCESS) {
        DWORD currentBuild = 0;
        DWORD size = sizeof(currentBuild);
        LSTATUS st = RegQueryValueExW(hKey, L"CurrentBuild", nullptr, nullptr, reinterpret_cast<LPBYTE>(&currentBuild), &size);
        RegCloseKey(hKey);
        if (st == ERROR_SUCCESS) return currentBuild >= 22000;
    }
    return false;
}

} // namespace NativeDock::Platform
