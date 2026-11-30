#pragma once

#include <string>
#include <vector>

namespace NativeDock {

enum class DockPosition {
    Bottom = 0,
    Left = 1,
    Right = 2
};

enum class DockAlignment {
    Left = 0,
    Center = 1,
    Right = 2
};

struct DockItemConfig {
    std::wstring name;
    std::wstring targetPath;
    std::wstring arguments;
    std::wstring workingDir;
    std::wstring customIconPath;
    bool isSeparator = false;
};

struct DockSettings {
    int configVersion = 1;

    // General
    bool startWithWindows = false;
    bool hideTaskbar = false;
    int monitorIndex = 0;

    // Appearance
    bool darkMode = true;
    float backgroundOpacity = 0.72f;
    float cornerRadius = 18.0f;
    float iconSpacing = 12.0f;
    float minDockLength = 120.0f;

    // Icons
    float iconSize = 48.0f;
    bool showRunningIndicators = true;

    // Effects
    bool enableMagnification = true;
    float maxMagnification = 1.45f;
    bool enableBounce = true;
    bool enableTooltips = true;

    // Behavior
    DockPosition position = DockPosition::Bottom;
    DockAlignment alignment = DockAlignment::Center;
    int edgeMargin = 10;
    bool autoHide = false;
    int revealDelayMs = 250;
};

class ConfigManager {
public:
    ConfigManager();

    bool Load();
    bool Save();
    bool Backup();
    void ResetToDefaults();

    DockSettings& GetSettings() { return m_settings; }
    const DockSettings& GetSettings() const { return m_settings; }

    std::vector<DockItemConfig>& GetItems() { return m_items; }
    const std::vector<DockItemConfig>& GetItems() const { return m_items; }

    std::wstring GetConfigDirectory() const;
    std::wstring GetConfigFilePath() const;

private:
    void EnsureDefaultItems();
    bool ParseJson(const std::string& json);
    std::string SerializeJson() const;

    DockSettings m_settings;
    std::vector<DockItemConfig> m_items;
};

} // namespace NativeDock
