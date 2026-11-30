#pragma once

#include <string>
#include <vector>
#include <filesystem>

namespace NativeDock {

enum class DockPosition { Bottom = 0, Left = 1, Right = 2 };
enum class DockAlignment { Left = 0, Center = 1, Right = 2 };   // for vertical docks: Top / Center / Bottom
enum class ThemeMode { System = 0, Dark = 1, Light = 2 };

struct DockItemConfig {
    std::wstring name;
    std::wstring targetPath;     // file path, "shell:..." folder, "ms-..." URI, "app:<AUMID>" store app, "special:<name>"
    std::wstring arguments;
    std::wstring workingDir;
    std::wstring customIconPath; // optional icon source (file) — empty = derive from target
    int iconIndex = 0;           // icon index inside customIconPath / .lnk icon location
    bool isSeparator = false;
};

struct DockSettings {
    int configVersion = 2;

    // General
    bool startWithWindows = false;
    bool hideTaskbar = false;
    bool alwaysOnTop = true;
    int monitorIndex = 0;

    // Behavior
    DockPosition position = DockPosition::Bottom;
    DockAlignment alignment = DockAlignment::Center;
    int edgeMargin = 8;
    bool autoHide = false;
    int hideDelayMs = 400;          // was revealDelayMs

    // Appearance
    ThemeMode theme = ThemeMode::System;
    float backgroundOpacity = 0.62f;
    bool backgroundBlur = true;
    float cornerRadius = 24.0f;
    float iconSize = 52.0f;
    float iconSpacing = 12.0f;
    float minDockLength = 0.0f;     // legacy field, preserved for older config files
    bool dockLengthAuto = true;      // auto fits the icons; manual uses dockLength
    float dockLength = 800.0f;       // total pill length in device-independent pixels
    bool iconShadows = true;

    // Effects
    bool enableMagnification = true;
    float maxMagnification = 1.6f;
    float magnifyRange = 2.4f;      // how many icons to each side are affected
    bool enableBounce = true;
    bool enableTooltips = true;

    // Dock contents
    bool showRunningIndicators = true;
    bool showRunningApps = true;
    bool showSettingsButton = true;
};

class ConfigManager {
public:
    ConfigManager();

    bool Load();                                   // returns false if the file was missing/corrupt and defaults were written
    bool Save();
    bool Backup();
    void ResetToDefaults(bool keepItems);

    DockSettings& Settings()             { return m_settings; }
    const DockSettings& Settings() const { return m_settings; }
    std::vector<DockItemConfig>& Items()             { return m_items; }
    const std::vector<DockItemConfig>& Items() const { return m_items; }

    std::filesystem::path Directory() const;
    std::filesystem::path FilePath() const;

    // Override the configuration directory (portable mode / --config). Call before Load().
    static void SetBaseDirectoryOverride(const std::filesystem::path& dir);
    static bool HasBaseDirectoryOverride();

    // Writes/reads whole files with proper wide-char paths.
    static bool ReadWholeFile(const std::filesystem::path& path, std::string& out);
    static bool WriteWholeFile(const std::filesystem::path& path, const std::string& data);

private:
    void EnsureDefaultItems();
    void ApplyFromJson(const struct JsonRoot& root);
    void ClampSettings();

    DockSettings m_settings;
    std::vector<DockItemConfig> m_items;
};

} // namespace NativeDock
