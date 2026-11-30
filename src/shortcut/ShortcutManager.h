#pragma once

#include "../config/ConfigManager.h"
#include <string>

namespace NativeDock {

class ShortcutManager {
public:
    static bool ResolveFileToDockItem(const std::wstring& filePath, DockItemConfig& outItem);
    static bool LaunchItem(const DockItemConfig& item);
    static bool IsValidExecutableOrUri(const std::wstring& targetPath);
};

} // namespace NativeDock
