#include "ConfigManager.h"

#include <windows.h>
#include <shlobj.h>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>

namespace NativeDock {

namespace {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], len, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &out[0], len);
    return out;
}

std::string EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string UnescapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char n = s[i + 1];
            switch (n) {
            case '"': out += '"'; ++i; break;
            case '\\': out += '\\'; ++i; break;
            case 'n': out += '\n'; ++i; break;
            case 'r': out += '\r'; ++i; break;
            case 't': out += '\t'; ++i; break;
            default: out += s[i]; break;
            }
        } else {
            out += s[i];
        }
    }
    return out;
}

bool ExtractStringField(const std::string& obj, const std::string& key, std::string& outVal) {
    std::string pat = "\"" + key + "\"";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return false;
    pos = obj.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    pos = obj.find('"', pos + 1);
    if (pos == std::string::npos) return false;
    size_t end = pos + 1;
    while (end < obj.size()) {
        if (obj[end] == '"' && obj[end - 1] != '\\') break;
        ++end;
    }
    if (end >= obj.size()) return false;
    outVal = UnescapeJson(obj.substr(pos + 1, end - pos - 1));
    return true;
}

bool ExtractNumberField(const std::string& obj, const std::string& key, double& outVal) {
    std::string pat = "\"" + key + "\"";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return false;
    pos = obj.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < obj.size() && std::isspace(static_cast<unsigned char>(obj[pos]))) ++pos;
    size_t end = pos;
    while (end < obj.size() && (std::isdigit(static_cast<unsigned char>(obj[end])) || obj[end] == '.' || obj[end] == '-')) {
        ++end;
    }
    if (end == pos) return false;
    try {
        outVal = std::stod(obj.substr(pos, end - pos));
        return true;
    } catch (...) {
        return false;
    }
}

bool ExtractBoolField(const std::string& obj, const std::string& key, bool& outVal) {
    std::string pat = "\"" + key + "\"";
    size_t pos = obj.find(pat);
    if (pos == std::string::npos) return false;
    pos = obj.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < obj.size() && std::isspace(static_cast<unsigned char>(obj[pos]))) ++pos;
    if (obj.compare(pos, 4, "true") == 0) {
        outVal = true;
        return true;
    }
    if (obj.compare(pos, 5, "false") == 0) {
        outVal = false;
        return true;
    }
    return false;
}

} // namespace

ConfigManager::ConfigManager() {
    EnsureDefaultItems();
}

std::wstring ConfigManager::GetConfigDirectory() const {
    PWSTR localAppData = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localAppData))) {
        dir = std::wstring(localAppData) + L"\\NativeDock";
        CoTaskMemFree(localAppData);
    } else {
        dir = L".\\NativeDockData";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring ConfigManager::GetConfigFilePath() const {
    return GetConfigDirectory() + L"\\config.json";
}

void ConfigManager::EnsureDefaultItems() {
    if (!m_items.empty()) return;

    m_items = {
        { L"File Explorer", L"C:\\Windows\\explorer.exe", L"", L"", L"", false },
        { L"Notepad", L"C:\\Windows\\System32\\notepad.exe", L"", L"", L"", false },
        { L"Command Prompt", L"C:\\Windows\\System32\\cmd.exe", L"", L"", L"", false },
        { L"Separator", L"", L"", L"", L"", true },
        { L"Settings", L"ms-settings:", L"", L"", L"", false }
    };
}

void ConfigManager::ResetToDefaults() {
    m_settings = DockSettings{};
    m_items.clear();
    EnsureDefaultItems();
}

bool ConfigManager::Load() {
    std::wstring path = GetConfigFilePath();
    std::ifstream in(WideToUtf8(path), std::ios::binary);
    if (!in.is_open()) {
        // Try backup recovery
        std::wstring bakPath = path + L".bak";
        std::ifstream bak(WideToUtf8(bakPath), std::ios::binary);
        if (bak.is_open()) {
            std::ostringstream ss;
            ss << bak.rdbuf();
            if (ParseJson(ss.str())) {
                Save();
                return true;
            }
        }
        ResetToDefaults();
        Save();
        return true;
    }

    std::ostringstream ss;
    ss << in.rdbuf();
    if (!ParseJson(ss.str())) {
        // Corrupted config: recover from backup or reset
        std::wstring bakPath = path + L".bak";
        std::ifstream bak(WideToUtf8(bakPath), std::ios::binary);
        if (bak.is_open()) {
            std::ostringstream bss;
            bss << bak.rdbuf();
            if (ParseJson(bss.str())) {
                Save();
                return true;
            }
        }
        ResetToDefaults();
        Save();
        return false;
    }

    return true;
}

bool ConfigManager::Save() {
    std::wstring path = GetConfigFilePath();
    std::wstring tmpPath = path + L".tmp";

    std::string json = SerializeJson();
    {
        std::ofstream out(WideToUtf8(tmpPath), std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(json.data(), static_cast<std::streamsize>(json.size()));
        out.flush();
        if (!out.good()) return false;
    }

    // Create backup of existing config before replacing
    CopyFileW(path.c_str(), (path + L".bak").c_str(), FALSE);
    return MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool ConfigManager::Backup() {
    std::wstring path = GetConfigFilePath();
    return CopyFileW(path.c_str(), (path + L".bak").c_str(), FALSE) != 0;
}

bool ConfigManager::ParseJson(const std::string& json) {
    if (json.find('{') == std::string::npos) return false;

    double num = 0.0;
    bool b = false;

    if (ExtractNumberField(json, "configVersion", num)) m_settings.configVersion = static_cast<int>(num);
    if (ExtractBoolField(json, "startWithWindows", b)) m_settings.startWithWindows = b;
    if (ExtractBoolField(json, "hideTaskbar", b)) m_settings.hideTaskbar = b;
    if (ExtractNumberField(json, "monitorIndex", num)) m_settings.monitorIndex = static_cast<int>(num);

    if (ExtractBoolField(json, "darkMode", b)) m_settings.darkMode = b;
    if (ExtractNumberField(json, "backgroundOpacity", num)) m_settings.backgroundOpacity = static_cast<float>(std::clamp(num, 0.1, 1.0));
    if (ExtractNumberField(json, "cornerRadius", num)) m_settings.cornerRadius = static_cast<float>(std::clamp(num, 0.0, 32.0));
    if (ExtractNumberField(json, "iconSpacing", num)) m_settings.iconSpacing = static_cast<float>(std::clamp(num, 4.0, 32.0));
    if (ExtractNumberField(json, "minDockLength", num)) m_settings.minDockLength = static_cast<float>(std::clamp(num, 120.0, 1200.0));

    if (ExtractNumberField(json, "iconSize", num)) m_settings.iconSize = static_cast<float>(std::clamp(num, 24.0, 96.0));
    if (ExtractBoolField(json, "showRunningIndicators", b)) m_settings.showRunningIndicators = b;

    if (ExtractBoolField(json, "enableMagnification", b)) m_settings.enableMagnification = b;
    if (ExtractNumberField(json, "maxMagnification", num)) m_settings.maxMagnification = static_cast<float>(std::clamp(num, 1.0, 2.2));
    if (ExtractBoolField(json, "enableBounce", b)) m_settings.enableBounce = b;
    if (ExtractBoolField(json, "enableTooltips", b)) m_settings.enableTooltips = b;

    if (ExtractNumberField(json, "position", num)) m_settings.position = static_cast<DockPosition>(std::clamp(static_cast<int>(num), 0, 2));
    if (ExtractNumberField(json, "alignment", num)) m_settings.alignment = static_cast<DockAlignment>(std::clamp(static_cast<int>(num), 0, 2));
    if (ExtractNumberField(json, "edgeMargin", num)) m_settings.edgeMargin = static_cast<int>(std::clamp(num, 0.0, 100.0));
    if (ExtractBoolField(json, "autoHide", b)) m_settings.autoHide = b;
    if (ExtractNumberField(json, "revealDelayMs", num)) m_settings.revealDelayMs = static_cast<int>(std::clamp(num, 0.0, 2000.0));

    size_t itemsPos = json.find("\"items\"");
    if (itemsPos != std::string::npos) {
        size_t arrStart = json.find('[', itemsPos);
        size_t arrEnd = json.rfind(']');
        if (arrStart != std::string::npos && arrEnd != std::string::npos && arrEnd > arrStart) {
            std::vector<DockItemConfig> parsedItems;
            size_t cur = arrStart + 1;
            while (cur < arrEnd) {
                size_t objStart = json.find('{', cur);
                if (objStart == std::string::npos || objStart >= arrEnd) break;
                size_t objEnd = json.find('}', objStart);
                if (objEnd == std::string::npos || objEnd > arrEnd) break;

                std::string obj = json.substr(objStart, objEnd - objStart + 1);
                DockItemConfig item;
                std::string s;
                if (ExtractStringField(obj, "name", s)) item.name = Utf8ToWide(s);
                if (ExtractStringField(obj, "targetPath", s)) item.targetPath = Utf8ToWide(s);
                if (ExtractStringField(obj, "arguments", s)) item.arguments = Utf8ToWide(s);
                if (ExtractStringField(obj, "workingDir", s)) item.workingDir = Utf8ToWide(s);
                if (ExtractStringField(obj, "customIconPath", s)) item.customIconPath = Utf8ToWide(s);
                if (ExtractBoolField(obj, "isSeparator", b)) item.isSeparator = b;

                if (item.isSeparator || !item.targetPath.empty()) {
                    parsedItems.push_back(std::move(item));
                }
                cur = objEnd + 1;
            }
            if (!parsedItems.empty()) {
                m_items = std::move(parsedItems);
            }
        }
    }

    return true;
}

std::string ConfigManager::SerializeJson() const {
    std::ostringstream ss;
    ss << "{\n";
    ss << "  \"configVersion\": " << m_settings.configVersion << ",\n";
    ss << "  \"startWithWindows\": " << (m_settings.startWithWindows ? "true" : "false") << ",\n";
    ss << "  \"hideTaskbar\": " << (m_settings.hideTaskbar ? "true" : "false") << ",\n";
    ss << "  \"monitorIndex\": " << m_settings.monitorIndex << ",\n";
    ss << "  \"darkMode\": " << (m_settings.darkMode ? "true" : "false") << ",\n";
    ss << "  \"backgroundOpacity\": " << m_settings.backgroundOpacity << ",\n";
    ss << "  \"cornerRadius\": " << m_settings.cornerRadius << ",\n";
    ss << "  \"iconSpacing\": " << m_settings.iconSpacing << ",\n";
    ss << "  \"minDockLength\": " << m_settings.minDockLength << ",\n";
    ss << "  \"iconSize\": " << m_settings.iconSize << ",\n";
    ss << "  \"showRunningIndicators\": " << (m_settings.showRunningIndicators ? "true" : "false") << ",\n";
    ss << "  \"enableMagnification\": " << (m_settings.enableMagnification ? "true" : "false") << ",\n";
    ss << "  \"maxMagnification\": " << m_settings.maxMagnification << ",\n";
    ss << "  \"enableBounce\": " << (m_settings.enableBounce ? "true" : "false") << ",\n";
    ss << "  \"enableTooltips\": " << (m_settings.enableTooltips ? "true" : "false") << ",\n";
    ss << "  \"position\": " << static_cast<int>(m_settings.position) << ",\n";
    ss << "  \"alignment\": " << static_cast<int>(m_settings.alignment) << ",\n";
    ss << "  \"edgeMargin\": " << m_settings.edgeMargin << ",\n";
    ss << "  \"autoHide\": " << (m_settings.autoHide ? "true" : "false") << ",\n";
    ss << "  \"revealDelayMs\": " << m_settings.revealDelayMs << ",\n";
    ss << "  \"items\": [\n";

    for (size_t i = 0; i < m_items.size(); ++i) {
        const auto& item = m_items[i];
        ss << "    {\n";
        ss << "      \"name\": \"" << EscapeJson(WideToUtf8(item.name)) << "\",\n";
        ss << "      \"targetPath\": \"" << EscapeJson(WideToUtf8(item.targetPath)) << "\",\n";
        ss << "      \"arguments\": \"" << EscapeJson(WideToUtf8(item.arguments)) << "\",\n";
        ss << "      \"workingDir\": \"" << EscapeJson(WideToUtf8(item.workingDir)) << "\",\n";
        ss << "      \"customIconPath\": \"" << EscapeJson(WideToUtf8(item.customIconPath)) << "\",\n";
        ss << "      \"isSeparator\": " << (item.isSeparator ? "true" : "false") << "\n";
        ss << "    }" << (i + 1 < m_items.size() ? "," : "") << "\n";
    }

    ss << "  ]\n";
    ss << "}\n";
    return ss.str();
}

} // namespace NativeDock
