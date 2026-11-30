#include "ShortcutManager.h"

#include <windows.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwctype>

namespace NativeDock {

namespace {

std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return s;
}

std::wstring GetFileNameWithoutExt(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    std::wstring file = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
    size_t dot = file.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        file = file.substr(0, dot);
    }
    return file;
}

std::wstring GetDirectoryFromPath(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    return path.substr(0, slash);
}

} // namespace

bool ShortcutManager::IsValidExecutableOrUri(const std::wstring& targetPath) {
    if (targetPath.empty()) return false;
    if (targetPath.rfind(L"ms-settings:", 0) == 0) return true;
    DWORD attrs = GetFileAttributesW(targetPath.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES;
}

bool ShortcutManager::ResolveFileToDockItem(const std::wstring& filePath, DockItemConfig& outItem) {
    if (filePath.empty()) return false;

    std::wstring lower = ToLower(filePath);
    if (lower.size() >= 4 && lower.compare(lower.size() - 4, 4, L".lnk") == 0) {
        Microsoft::WRL::ComPtr<IShellLinkW> shellLink;
        HRESULT hr = CoCreateInstance(
            CLSID_ShellLink,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(shellLink.GetAddressOf())
        );
        if (FAILED(hr)) return false;

        Microsoft::WRL::ComPtr<IPersistFile> persistFile;
        hr = shellLink.As(&persistFile);
        if (FAILED(hr)) return false;

        hr = persistFile->Load(filePath.c_str(), STGM_READ);
        if (FAILED(hr)) return false;

        wchar_t target[MAX_PATH]{};
        wchar_t args[1024]{};
        wchar_t workDir[MAX_PATH]{};
        wchar_t iconPath[MAX_PATH]{};
        int iconIndex = 0;

        shellLink->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH);
        shellLink->GetArguments(args, 1024);
        shellLink->GetWorkingDirectory(workDir, MAX_PATH);
        shellLink->GetIconLocation(iconPath, MAX_PATH, &iconIndex);

        if (target[0] == L'\0') return false;

        outItem.name = GetFileNameWithoutExt(filePath);
        outItem.targetPath = target;
        outItem.arguments = args;
        outItem.workingDir = (workDir[0] != L'\0') ? workDir : GetDirectoryFromPath(target);
        outItem.customIconPath = iconPath;
        outItem.isSeparator = false;
        return true;
    }

    if (lower.size() >= 4 && lower.compare(lower.size() - 4, 4, L".exe") == 0) {
        if (!IsValidExecutableOrUri(filePath)) return false;
        outItem.name = GetFileNameWithoutExt(filePath);
        outItem.targetPath = filePath;
        outItem.arguments.clear();
        outItem.workingDir = GetDirectoryFromPath(filePath);
        outItem.customIconPath.clear();
        outItem.isSeparator = false;
        return true;
    }

    return false;
}

bool ShortcutManager::LaunchItem(const DockItemConfig& item) {
    if (item.isSeparator || !IsValidExecutableOrUri(item.targetPath)) {
        return false;
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(SHELLEXECUTEINFOW);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"open";
    sei.lpFile = item.targetPath.c_str();
    sei.lpParameters = item.arguments.empty() ? nullptr : item.arguments.c_str();
    sei.lpDirectory = item.workingDir.empty() ? nullptr : item.workingDir.c_str();
    sei.nShow = SW_SHOWNORMAL;

    return ShellExecuteExW(&sei) != FALSE;
}

} // namespace NativeDock
