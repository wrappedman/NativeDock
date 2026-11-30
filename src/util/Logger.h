#pragma once

#include <string>
#include <filesystem>

namespace NativeDock {

// Very small thread-safe file logger. Logs are written to <configDir>\nativedock.log
// and truncated on startup when they exceed ~256 KB.
class Logger {
public:
    static void Init(const std::filesystem::path& configDir);
    static void Shutdown();

    static void Info(const std::string& msg);
    static void Warn(const std::string& msg);
    static void Error(const std::string& msg);

    static void Info(const std::wstring& msg)  { Info(Wide(msg)); }
    static void Warn(const std::wstring& msg)  { Warn(Wide(msg)); }
    static void Error(const std::wstring& msg) { Error(Wide(msg)); }

    static void Hr(const char* what, long hr);  // logs a warning when hr is a failure

private:
    static std::string Wide(const std::wstring& w);
    static void Write(const char* level, const std::string& msg);
};

} // namespace NativeDock

#define ND_LOGI(msg) ::NativeDock::Logger::Info(msg)
#define ND_LOGW(msg) ::NativeDock::Logger::Warn(msg)
#define ND_LOGE(msg) ::NativeDock::Logger::Error(msg)
#define ND_LOGHR(what, hr) ::NativeDock::Logger::Hr(what, static_cast<long>(hr))
