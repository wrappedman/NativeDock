#include "common/WinCompat.h"
#include "shortcut/ShortcutManager.h"
#include "util/Platform.h"
#include "util/StringUtils.h"
#include "util/Logger.h"

#include <shellapi.h>
#include <shobjidl.h>
#include <shlguid.h>
#include <wrl/client.h>

namespace NativeDock {

using Microsoft::WRL::ComPtr;

namespace {

struct UriMapping {
    const wchar_t* uri;
    const wchar_t* processName;
    const wchar_t* aumid;   // optional: store app used for the icon
};

// URIs we know how to map to a process (running indicator) and an icon source.
const UriMapping kUriMappings[] = {
    { L"microsoft-edge:",     L"msedge.exe",      L"Microsoft.MicrosoftEdge_8wekyb3d8bbwe!MicrosoftEdge" },
    { L"ms-settings:",        L"SystemSettings.exe", nullptr },
    { L"ms-windows-store:",   L"WinStore.App.exe",  L"Microsoft.WindowsStore_8wekyb3d8bbwe!App" },
    { L"ms-screenclip:",      L"ScreenSketch.exe",  L"Microsoft.ScreenSketch_8wekyb3d8bbwe!App" },
    { L"ms-calculator:",      L"Calculator.exe",    L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App" },
    { L"ms-photos:",          L"Microsoft.Photos.exe", L"Microsoft.Windows.Photos_8wekyb3d8bbwe!App" },
    { L"windowsdefender:",    L"SecHealthUI.exe",   L"Microsoft.SecHealthUI_8wekyb3d8bbwe!SecHealthUI" },
    { L"mspaint:",            L"PaintApp.exe",      L"Microsoft.Paint_8wekyb3d8bbwe!App" },
    { L"ms-notepad:",         L"Notepad.exe",       L"Microsoft.WindowsNotepad_8wekyb3d8bbwe!App" },
};

const UriMapping* FindUriMapping(const std::wstring& uri) {
    std::wstring lower = ToLower(uri);
    for (const auto& m : kUriMappings) {
        if (IStartsWith(lower, m.uri)) return &m;
    }
    return nullptr;
}

std::wstring ResolveSpecial(const std::wstring& name) {
    // "special:<name>" -> concrete launchable target. Only a few names are truly special;
    // the rest map to a System32 executable.
    std::wstring n = ToLower(name);
    if (n == L"start" || n == L"showdesktop" || n == L"clock") return L"special:" + n;
    if (n == L"explorer") return WindowsDirectory() + L"\\explorer.exe";
    const std::wstring sys = SystemDirectory();
    if (n == L"taskmgr")    return sys + L"\\taskmgr.exe";
    if (n == L"notepad")    return sys + L"\\notepad.exe";
    if (n == L"charmap")    return sys + L"\\charmap.exe";
    if (n == L"regedit")    return sys + L"\\regedit.exe";
    if (n == L"control")    return sys + L"\\control.exe";
    if (n == L"mmc")        return sys + L"\\mmc.exe";
    if (n == L"cmd")        return sys + L"\\cmd.exe";
    if (n == L"powershell") return sys + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    if (n == L"snipping")   return sys + L"\\SnippingTool.exe";
    if (n == L"mspaint")    return sys + L"\\mspaint.exe";
    return {};
}

} // namespace

TargetInfo ClassifyTarget(const std::wstring& target) {
    TargetInfo info;
    if (target.empty()) return info;

    if (IStartsWith(target, L"shell:") || IStartsWith(target, L"shell:::")) {
        info.kind = TargetKind::ShellFolder;
        info.data = target;
        return info;
    }
    if (IStartsWith(target, L"app:")) {
        info.kind = TargetKind::StoreApp;
        info.data = target.substr(4);
        return info;
    }
    if (IStartsWith(target, L"special:")) {
        info.kind = TargetKind::Special;
        info.data = ToLower(target.substr(8));
        return info;
    }
    // A URI has a scheme but no path separators / drive letter before the ':'.
    size_t colon = target.find(L':');
    if (colon != std::wstring::npos && colon > 1 &&
        target.find_first_of(L"\\/") == std::wstring::npos &&
        !(colon == 1 && iswalpha(target[0]))) {
        info.kind = TargetKind::Uri;
        info.data = target;
        return info;
    }
    info.kind = TargetKind::File;
    info.data = target;
    return info;
}

std::wstring ProcessNameForUri(const std::wstring& uri) {
    const UriMapping* m = FindUriMapping(uri);
    return m ? std::wstring(m->processName) : std::wstring();
}

std::wstring IconParsingNameForTarget(const std::wstring& target) {
    TargetInfo t = ClassifyTarget(target);
    switch (t.kind) {
    case TargetKind::ShellFolder:
        return t.data;
    case TargetKind::StoreApp:
        return L"shell:AppsFolder\\" + t.data;
    case TargetKind::Uri: {
        const UriMapping* m = FindUriMapping(t.data);
        if (m && m->aumid) return std::wstring(L"shell:AppsFolder\\") + m->aumid;
        return {};
    }
    default:
        return {};
    }
}

bool ShortcutManager::IsFilePathTarget(const std::wstring& target) {
    return ClassifyTarget(target).kind == TargetKind::File;
}

std::wstring ShortcutManager::DisplayNameForFile(const std::wstring& path) {
    std::wstring ext = GetExtension(path);
    if (ext == L".exe" || ext == L".dll" || ext == L".msc" || ext == L".cpl") {
        std::wstring desc = Platform::FileDescription(path);
        if (!desc.empty()) return desc;
    }
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_DISPLAYNAME)) {
        return sfi.szDisplayName;
    }
    return GetFileNameWithoutExt(path);
}

bool ShortcutManager::ResolveFileToDockItem(const std::wstring& filePath, DockItemConfig& outItem) {
    if (filePath.empty()) return false;

    if (IEndsWith(filePath, L".lnk")) {
        ComPtr<IShellLinkW> shellLink;
        HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(shellLink.GetAddressOf()));
        if (FAILED(hr)) return false;

        ComPtr<IPersistFile> persistFile;
        if (FAILED(shellLink.As(&persistFile))) return false;
        if (FAILED(persistFile->Load(filePath.c_str(), STGM_READ))) return false;

        wchar_t target[MAX_PATH]{};
        wchar_t args[INFOTIPSIZE]{};
        wchar_t workDir[MAX_PATH]{};
        wchar_t iconPath[MAX_PATH]{};
        int iconIndex = 0;

        shellLink->GetPath(target, MAX_PATH, nullptr, SLGP_UNCPRIORITY);
        shellLink->GetArguments(args, INFOTIPSIZE);
        shellLink->GetWorkingDirectory(workDir, MAX_PATH);
        shellLink->GetIconLocation(iconPath, MAX_PATH, &iconIndex);

        if (target[0] == L'\0') {
            // Could be a shell item / UWP shortcut — keep the .lnk itself as the target.
            outItem.targetPath = filePath;
        } else {
            outItem.targetPath = ExpandEnv(target);
        }
        outItem.name = GetFileNameWithoutExt(filePath);
        outItem.arguments = args;
        outItem.workingDir = (workDir[0] != L'\0') ? workDir : GetDirectory(outItem.targetPath);
        outItem.customIconPath = (iconPath[0] != L'\0') ? ExpandEnv(iconPath) : L"";
        outItem.iconIndex = iconIndex;
        outItem.isSeparator = false;
        return true;
    }

    DWORD attrs = GetFileAttributesW(filePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return false;

    outItem.name = DisplayNameForFile(filePath);
    outItem.targetPath = filePath;
    outItem.arguments.clear();
    outItem.workingDir = (attrs & FILE_ATTRIBUTE_DIRECTORY) ? filePath : GetDirectory(filePath);
    outItem.customIconPath.clear();
    outItem.iconIndex = 0;
    outItem.isSeparator = false;
    return true;
}

bool ShortcutManager::CreateItemFromTarget(const std::wstring& target, const std::wstring& displayName, DockItemConfig& outItem) {
    outItem = DockItemConfig{};
    TargetInfo t = ClassifyTarget(target);
    if (t.kind == TargetKind::Unknown) return false;

    if (t.kind == TargetKind::Special) {
        std::wstring resolved = ResolveSpecial(t.data);
        if (resolved.empty()) return false;
        outItem.targetPath = resolved;
    } else {
        outItem.targetPath = target;
    }

    if (!TargetExists(outItem)) return false;

    if (ClassifyTarget(outItem.targetPath).kind == TargetKind::File) {
        outItem.workingDir = GetDirectory(outItem.targetPath);
        if (displayName.empty()) outItem.name = DisplayNameForFile(outItem.targetPath);
    }
    if (outItem.name.empty()) {
        outItem.name = !displayName.empty() ? displayName : target;
    }
    return true;
}

bool ShortcutManager::TargetExists(const DockItemConfig& item) {
    TargetInfo t = ClassifyTarget(item.targetPath);
    switch (t.kind) {
    case TargetKind::File: {
        DWORD attrs = GetFileAttributesW(t.data.c_str());
        return attrs != INVALID_FILE_ATTRIBUTES;
    }
    case TargetKind::Special:
        return t.data == L"start" || t.data == L"showdesktop" || t.data == L"clock";   // drawn by the dock
    case TargetKind::Unknown:
        return false;
    default:
        return true;
    }
}

bool ShortcutManager::LaunchItem(const DockItemConfig& item, const std::vector<std::wstring>* files, HWND owner) {
    if (item.isSeparator) return false;
    TargetInfo t = ClassifyTarget(item.targetPath);
    if (t.kind == TargetKind::Unknown) return false;

    std::wstring parameters = item.arguments;
    if (files && !files->empty()) {
        for (const auto& f : *files) {
            if (!parameters.empty()) parameters += L' ';
            parameters += QuoteArgument(f);
        }
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC | SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = owner;
    sei.nShow = SW_SHOWNORMAL;
    sei.lpVerb = L"open";

    std::wstring explorerPath;   // must outlive ShellExecuteExW below
    switch (t.kind) {
    case TargetKind::File:
        sei.lpFile = t.data.c_str();
        sei.lpParameters = parameters.empty() ? nullptr : parameters.c_str();
        sei.lpDirectory = item.workingDir.empty() ? nullptr : item.workingDir.c_str();
        break;
    case TargetKind::ShellFolder:
        explorerPath = WindowsDirectory() + L"\\explorer.exe";
        sei.lpFile = explorerPath.c_str();
        sei.lpParameters = t.data.c_str();
        break;
    case TargetKind::StoreApp:
        explorerPath = WindowsDirectory() + L"\\explorer.exe";
        parameters = L"shell:AppsFolder\\" + t.data;
        sei.lpFile = explorerPath.c_str();
        sei.lpParameters = parameters.c_str();
        break;
    case TargetKind::Uri:
        sei.lpFile = t.data.c_str();
        sei.lpParameters = parameters.empty() ? nullptr : parameters.c_str();
        break;
    case TargetKind::Special:
        if (t.data == L"start") { Platform::OpenStartMenu(); return true; }
        if (t.data == L"showdesktop") { Platform::ToggleShowDesktop(); return true; }
        if (t.data == L"clock") { sei.lpFile = L"ms-clock:"; break; }   // the Windows Clock app
        sei.lpFile = t.data.c_str();
        break;
    default:
        return false;
    }

    if (!ShellExecuteExW(&sei)) {
        ND_LOGE(L"ShellExecuteEx failed for " + item.targetPath + L" (error " + std::to_wstring(GetLastError()) + L")");
        return false;
    }
    // Let the freshly started process bring its window to the front despite the foreground lock.
    if (sei.hProcess) {
        DWORD pid = GetProcessId(sei.hProcess);
        if (pid) AllowSetForegroundWindow(pid);
        CloseHandle(sei.hProcess);
    }
    return true;
}

} // namespace NativeDock
