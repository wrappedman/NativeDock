#include "common/WinCompat.h"
#include "config/ConfigManager.h"
#include "util/Json.h"
#include "util/StringUtils.h"
#include "util/Logger.h"

#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <system_error>
#include <utility>

namespace NativeDock {

// Small adapter so ConfigManager.h does not need to expose Json::Value.
struct JsonRoot {
    Json::Value value;
};

namespace {

std::atomic_bool g_hasOverride{ false };
std::wstring g_overrideDir;

constexpr int kConfigVersion = 2;

std::wstring GetString(const Json::Value& v, const char* key, const std::wstring& def = {}) {
    const Json::Value& f = v[key];
    return f.IsString() ? Utf8ToWide(f.AsString()) : def;
}

// Reads `key` from `section`, falling back to the legacy flat layout (root).
float GetNum(const Json::Value& root, const Json::Value& section, const char* key, float def) {
    const Json::Value& a = section[key];
    if (a.IsNumber()) return static_cast<float>(a.AsNumber());
    const Json::Value& b = root[key];
    if (b.IsNumber()) return static_cast<float>(b.AsNumber());
    return def;
}

bool GetBool(const Json::Value& root, const Json::Value& section, const char* key, bool def) {
    const Json::Value& a = section[key];
    if (a.IsBool()) return a.AsBool();
    const Json::Value& b = root[key];
    if (b.IsBool()) return b.AsBool();
    return def;
}

int GetInt(const Json::Value& root, const Json::Value& section, const char* key, int def) {
    const Json::Value& a = section[key];
    if (a.IsNumber()) return a.AsInt();
    const Json::Value& b = root[key];
    if (b.IsNumber()) return b.AsInt();
    return def;
}

std::wstring LegacyTargetName(const std::wstring& target) {
    if (target == L"explorer") return L"File Explorer";
    if (target == L"notepad") return L"Notepad";
    if (target == L"cmd") return L"Command Prompt";
    if (target == L"taskmgr") return L"Task Manager";
    return GetFileNameWithoutExt(target);
}

} // namespace

ConfigManager::ConfigManager() {
    EnsureDefaultItems();
}

void ConfigManager::SetBaseDirectoryOverride(const std::filesystem::path& dir) {
    g_overrideDir = dir.wstring();
    g_hasOverride = true;
}

bool ConfigManager::HasBaseDirectoryOverride() {
    return g_hasOverride.load();
}

std::filesystem::path ConfigManager::Directory() const {
    if (g_hasOverride.load() && !g_overrideDir.empty()) {
        std::filesystem::path dir(g_overrideDir);
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return dir;
    }
    PWSTR localAppData = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localAppData))) {
        dir = std::wstring(localAppData) + L"\\NativeDock";
        CoTaskMemFree(localAppData);
    } else {
        dir = (ExecutableDirectory() / L"NativeDockData").wstring();
    }
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(dir), ec);
    return std::filesystem::path(dir);
}

std::filesystem::path ConfigManager::FilePath() const {
    return Directory() / L"config.json";
}

bool ConfigManager::ReadWholeFile(const std::filesystem::path& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    out.clear();
    char buf[65536];
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(h, buf, sizeof(buf), &read, nullptr) || read == 0) break;
        out.append(buf, read);
    }
    CloseHandle(h);
    return true;
}

bool ConfigManager::WriteWholeFile(const std::filesystem::path& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    if (ok) ok = FlushFileBuffers(h);
    CloseHandle(h);
    return ok != FALSE && written == data.size();
}

void ConfigManager::EnsureDefaultItems() {
    m_items.clear();
    const std::wstring win = WindowsDirectory();
    const std::wstring sys = SystemDirectory();
    m_items.push_back({ L"File Explorer",  win + L"\\explorer.exe", L"", L"", L"", 0, false });
    m_items.push_back({ L"Microsoft Edge", L"microsoft-edge:",       L"", L"", L"", 0, false });
    m_items.push_back({ L"Notepad",        sys + L"\\notepad.exe",   L"", L"", L"", 0, false });
    m_items.push_back({ L"",               L"",                     L"", L"", L"", 0, true  });
    m_items.push_back({ L"This PC",        L"shell:MyComputerFolder",   L"", L"", L"", 0, false });
    m_items.push_back({ L"Recycle Bin",    L"shell:RecycleBinFolder",   L"", L"", L"", 0, false });
}

void ConfigManager::ResetToDefaults(bool keepItems) {
    m_settings = DockSettings{};
    if (!keepItems) {
        EnsureDefaultItems();
    }
}

void ConfigManager::ClampSettings() {
    auto& s = m_settings;
    s.configVersion = kConfigVersion;
    s.monitorIndex = std::max(0, s.monitorIndex);
    s.edgeMargin = std::clamp(s.edgeMargin, 0, 200);
    s.hideDelayMs = std::clamp(s.hideDelayMs, 100, 5000);
    s.backgroundOpacity = std::clamp(s.backgroundOpacity, 0.05f, 1.0f);
    s.cornerRadius = std::clamp(s.cornerRadius, 0.0f, 64.0f);
    s.iconSize = std::clamp(s.iconSize, 24.0f, 128.0f);
    s.iconSpacing = std::clamp(s.iconSpacing, 0.0f, 48.0f);
    s.minDockLength = std::clamp(s.minDockLength, 0.0f, 2000.0f);
    s.dockLength = std::clamp(s.dockLength, 100.0f, 4000.0f);
    s.maxMagnification = std::clamp(s.maxMagnification, 1.0f, 3.0f);
    s.magnifyRange = std::clamp(s.magnifyRange, 0.5f, 6.0f);
    s.position = static_cast<DockPosition>(std::clamp(static_cast<int>(s.position), 0, 2));
    s.alignment = static_cast<DockAlignment>(std::clamp(static_cast<int>(s.alignment), 0, 2));
    s.theme = static_cast<ThemeMode>(std::clamp(static_cast<int>(s.theme), 0, 2));
}

bool ConfigManager::Load() {
    const std::filesystem::path path = FilePath();
    std::string text;
    bool existed = ReadWholeFile(path, text);

    JsonRoot wrap;
    std::string err;
    bool parsed = existed && Json::Parse(text, wrap.value, err);

    if (existed && !parsed) {
        ND_LOGW(L"config.json is corrupt: " + Utf8ToWide(err));
        // Fall back to the backup copy.
        std::string bak;
        std::string bakErr;
        if (ReadWholeFile(path.wstring() + L".bak", bak) && Json::Parse(bak, wrap.value, bakErr)) {
            parsed = true;
            ND_LOGI(L"restored config from config.json.bak");
        }
    }

    if (!parsed) {
        ResetToDefaults(/*keepItems=*/!existed ? false : true);
        Save();
        return false;
    }

    // Preserve defaults when the file has no items section at all.
    m_items.clear();
    ApplyFromJson(wrap);
    ClampSettings();
    return true;
}

void ConfigManager::ApplyFromJson(const JsonRoot& rootWrap) {
    const Json::Value& root = rootWrap.value;
    auto& s = m_settings;

    s.configVersion = GetInt(root, root, "configVersion", kConfigVersion);

    const Json::Value& general = root["general"];
    s.startWithWindows = GetBool(root, general, "startWithWindows", s.startWithWindows);
    s.hideTaskbar = GetBool(root, general, "hideTaskbar", s.hideTaskbar);
    s.alwaysOnTop = GetBool(root, general, "alwaysOnTop", s.alwaysOnTop);
    s.monitorIndex = GetInt(root, general, "monitorIndex", s.monitorIndex);

    const Json::Value& behavior = root["behavior"];
    s.position = static_cast<DockPosition>(GetInt(root, behavior, "position", static_cast<int>(s.position)));
    s.alignment = static_cast<DockAlignment>(GetInt(root, behavior, "alignment", static_cast<int>(s.alignment)));
    s.edgeMargin = GetInt(root, behavior, "edgeMargin", s.edgeMargin);
    s.autoHide = GetBool(root, behavior, "autoHide", s.autoHide);
    if (behavior.Has("hideDelayMs")) {
        s.hideDelayMs = GetInt(root, behavior, "hideDelayMs", s.hideDelayMs);
    } else {
        s.hideDelayMs = GetInt(root, behavior, "revealDelayMs", s.hideDelayMs);
    }
    s.showRunningIndicators = GetBool(root, behavior, "showRunningIndicators", s.showRunningIndicators);
    s.showRunningApps = GetBool(root, behavior, "showRunningApps", s.showRunningApps);
    s.showSettingsButton = GetBool(root, behavior, "showSettingsButton", s.showSettingsButton);

    const Json::Value& appearance = root["appearance"];
    s.theme = static_cast<ThemeMode>(GetInt(root, appearance, "theme", static_cast<int>(s.theme)));
    s.backgroundOpacity = GetNum(root, appearance, "backgroundOpacity", s.backgroundOpacity);
    s.backgroundBlur = GetBool(root, appearance, "backgroundBlur", s.backgroundBlur);
    s.cornerRadius = GetNum(root, appearance, "cornerRadius", s.cornerRadius);
    s.iconSize = GetNum(root, appearance, "iconSize", s.iconSize);
    s.iconSpacing = GetNum(root, appearance, "iconSpacing", s.iconSpacing);
    s.minDockLength = GetNum(root, appearance, "minDockLength", s.minDockLength);
    s.dockLengthAuto = GetBool(root, appearance, "dockLengthAuto", s.dockLengthAuto);
    s.dockLength = GetNum(root, appearance, "dockLength", s.dockLength);
    s.iconShadows = GetBool(root, appearance, "iconShadows", s.iconShadows);

    const Json::Value& effects = root["effects"];
    s.enableMagnification = GetBool(root, effects, "enableMagnification", s.enableMagnification);
    s.maxMagnification = GetNum(root, effects, "maxMagnification", s.maxMagnification);
    s.magnifyRange = GetNum(root, effects, "magnifyRange", s.magnifyRange);
    s.enableBounce = GetBool(root, effects, "enableBounce", s.enableBounce);
    s.enableTooltips = GetBool(root, effects, "enableTooltips", s.enableTooltips);

    const Json::Value& items = root["items"];
    if (items.IsArray()) {
        for (const Json::Value& it : items.AsArray()) {
            if (!it.IsObject()) continue;
            DockItemConfig item;
            item.name = GetString(it, "name");
            item.targetPath = GetString(it, "target", GetString(it, "targetPath"));
            item.arguments = GetString(it, "arguments");
            item.workingDir = GetString(it, "workingDir");
            item.customIconPath = GetString(it, "iconPath", GetString(it, "customIconPath"));
            item.iconIndex = it["iconIndex"].IsNumber() ? it["iconIndex"].AsInt() : 0;
            item.isSeparator = it["separator"].IsBool() ? it["separator"].AsBool() : it["isSeparator"].AsBool(false);

            if (item.isSeparator || !item.targetPath.empty()) {
                if (item.name.empty() && !item.targetPath.empty()) {
                    item.name = LegacyTargetName(item.targetPath);
                }
                m_items.push_back(std::move(item));
            }
        }
    } else {
        EnsureDefaultItems();
    }
}

bool ConfigManager::Save() {
    Json::Value root = Json::Value::MakeObject();
    const auto& s = m_settings;

    root.Set("configVersion", Json::Value::MakeNumber(kConfigVersion));

    Json::Value general = Json::Value::MakeObject();
    general.Set("startWithWindows", Json::Value::MakeBool(s.startWithWindows));
    general.Set("hideTaskbar", Json::Value::MakeBool(s.hideTaskbar));
    general.Set("alwaysOnTop", Json::Value::MakeBool(s.alwaysOnTop));
    general.Set("monitorIndex", Json::Value::MakeNumber(s.monitorIndex));
    root.Set("general", std::move(general));

    Json::Value behavior = Json::Value::MakeObject();
    behavior.Set("position", Json::Value::MakeNumber(static_cast<int>(s.position)));
    behavior.Set("alignment", Json::Value::MakeNumber(static_cast<int>(s.alignment)));
    behavior.Set("edgeMargin", Json::Value::MakeNumber(s.edgeMargin));
    behavior.Set("autoHide", Json::Value::MakeBool(s.autoHide));
    behavior.Set("hideDelayMs", Json::Value::MakeNumber(s.hideDelayMs));
    behavior.Set("showRunningIndicators", Json::Value::MakeBool(s.showRunningIndicators));
    behavior.Set("showRunningApps", Json::Value::MakeBool(s.showRunningApps));
    behavior.Set("showSettingsButton", Json::Value::MakeBool(s.showSettingsButton));
    root.Set("behavior", std::move(behavior));

    Json::Value appearance = Json::Value::MakeObject();
    appearance.Set("theme", Json::Value::MakeNumber(static_cast<int>(s.theme)));
    appearance.Set("backgroundOpacity", Json::Value::MakeNumber(s.backgroundOpacity));
    appearance.Set("backgroundBlur", Json::Value::MakeBool(s.backgroundBlur));
    appearance.Set("cornerRadius", Json::Value::MakeNumber(s.cornerRadius));
    appearance.Set("iconSize", Json::Value::MakeNumber(s.iconSize));
    appearance.Set("iconSpacing", Json::Value::MakeNumber(s.iconSpacing));
    appearance.Set("minDockLength", Json::Value::MakeNumber(s.minDockLength));
    appearance.Set("dockLengthAuto", Json::Value::MakeBool(s.dockLengthAuto));
    appearance.Set("dockLength", Json::Value::MakeNumber(s.dockLength));
    appearance.Set("iconShadows", Json::Value::MakeBool(s.iconShadows));
    root.Set("appearance", std::move(appearance));

    Json::Value effects = Json::Value::MakeObject();
    effects.Set("enableMagnification", Json::Value::MakeBool(s.enableMagnification));
    effects.Set("maxMagnification", Json::Value::MakeNumber(s.maxMagnification));
    effects.Set("magnifyRange", Json::Value::MakeNumber(s.magnifyRange));
    effects.Set("enableBounce", Json::Value::MakeBool(s.enableBounce));
    effects.Set("enableTooltips", Json::Value::MakeBool(s.enableTooltips));
    root.Set("effects", std::move(effects));

    Json::Value items = Json::Value::MakeArray();
    items.Reserve(m_items.size());
    for (const auto& item : m_items) {
        Json::Value o = Json::Value::MakeObject();
        o.Set("name", Json::Value::MakeString(WideToUtf8(item.name)));
        o.Set("target", Json::Value::MakeString(WideToUtf8(item.targetPath)));
        o.Set("arguments", Json::Value::MakeString(WideToUtf8(item.arguments)));
        o.Set("workingDir", Json::Value::MakeString(WideToUtf8(item.workingDir)));
        o.Set("iconPath", Json::Value::MakeString(WideToUtf8(item.customIconPath)));
        o.Set("iconIndex", Json::Value::MakeNumber(item.iconIndex));
        o.Set("separator", Json::Value::MakeBool(item.isSeparator));
        items.Push(std::move(o));
    }
    root.Set("items", std::move(items));

    const std::string json = root.Dump(2);

    // Atomic-ish write: tmp -> replace, keeping one .bak generation.
    const std::filesystem::path path = FilePath();
    const std::filesystem::path tmp = std::filesystem::path(path.wstring() + L".tmp");
    if (!WriteWholeFile(tmp, json)) {
        ND_LOGE(L"failed to write " + tmp.wstring());
        return false;
    }
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) {
        std::filesystem::copy_file(path, std::filesystem::path(path.wstring() + L".bak"),
                                   std::filesystem::copy_options::overwrite_existing, ec);
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ND_LOGE(L"MoveFileEx failed: " + std::to_wstring(GetLastError()));
        return false;
    }
    return true;
}

bool ConfigManager::Backup() {
    const std::filesystem::path path = FilePath();
    if (!std::filesystem::exists(path)) return false;
    std::error_code ec;
    std::filesystem::copy_file(path, std::filesystem::path(path.wstring() + L".bak"),
                               std::filesystem::copy_options::overwrite_existing, ec);
    return !ec;
}

} // namespace NativeDock
