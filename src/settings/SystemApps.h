#pragma once

#include <cstddef>

namespace NativeDock {

// Built-in Windows locations / apps offered by "Add Windows app...".
// `target` follows DockItemConfig::targetPath conventions (see ShortcutManager::ClassifyTarget).
struct SystemApp {
    const wchar_t* name;
    const wchar_t* target;
};

const SystemApp* SystemApps();
size_t SystemAppCount();

} // namespace NativeDock
