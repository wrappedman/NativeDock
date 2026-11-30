#pragma once

#include "../config/ConfigManager.h"

#include <string>
#include <vector>

namespace NativeDock {

enum class TargetKind { Unknown, File, ShellFolder, Uri, StoreApp, Special };

struct TargetInfo {
    TargetKind kind = TargetKind::Unknown;
    std::wstring data;   // File: path · ShellFolder: "shell:..." · Uri: the URI · StoreApp: AUMID · Special: name
};

// Classifies a DockItemConfig::targetPath string.
TargetInfo ClassifyTarget(const std::wstring& target);

// "microsoft-edge:" -> "msedge.exe" (lower-case) so running-app detection works for URIs.
std::wstring ProcessNameForUri(const std::wstring& uri);

// Shell parsing name that yields the right icon for a target ("app:<AUMID>" -> "shell:AppsFolder\<AUMID>").
std::wstring IconParsingNameForTarget(const std::wstring& target);

class ShortcutManager {
public:
    // Builds a dock item from a file-system path (.lnk, .exe, folder, document, ...).
    static bool ResolveFileToDockItem(const std::wstring& filePath, DockItemConfig& outItem);

    // Builds a dock item from any supported target string (used by "Add Windows app").
    static bool CreateItemFromTarget(const std::wstring& target, const std::wstring& displayName, DockItemConfig& outItem);

    // Launches an item, optionally passing files (drop-on-icon). Returns false on failure.
    static bool LaunchItem(const DockItemConfig& item, const std::vector<std::wstring>* files = nullptr, HWND owner = nullptr);

    static bool TargetExists(const DockItemConfig& item);
    static bool IsFilePathTarget(const std::wstring& target);

    // Human readable name for a file (FileDescription of the exe, shell display name, ...).
    static std::wstring DisplayNameForFile(const std::wstring& path);
};

} // namespace NativeDock
