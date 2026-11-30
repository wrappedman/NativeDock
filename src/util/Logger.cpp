#include "common/WinCompat.h"
#include "util/Logger.h"
#include "util/StringUtils.h"

#include <cstdio>
#include <ctime>
#include <mutex>
#include <system_error>

namespace NativeDock {

namespace {
    std::mutex g_mutex;
    std::filesystem::path g_logPath;
}

std::string Logger::Wide(const std::wstring& w) { return WideToUtf8(w); }

void Logger::Init(const std::filesystem::path& configDir) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_logPath = configDir / L"nativedock.log";
    std::error_code ec;
    if (std::filesystem::file_size(g_logPath, ec) > 256 * 1024 && !ec) {
        std::filesystem::remove(g_logPath, ec);
    }
    Write("INFO", "---- NativeDock started ----");
}

void Logger::Shutdown() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_logPath.clear();
}

void Logger::Write(const char* level, const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_logPath.empty()) return;
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_logPath.c_str(), L"a") != 0 || !f) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::fprintf(f, "[%02u:%02u:%02u.%03u] %-5s %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, level, msg.c_str());
    std::fclose(f);
}

void Logger::Info(const std::string& msg)  { Write("INFO", msg); }
void Logger::Warn(const std::string& msg)  { Write("WARN", msg); }
void Logger::Error(const std::string& msg) { Write("ERROR", msg); }

void Logger::Hr(const char* what, long hr) {
    if (hr < 0) {
        Write("WARN", FormatA("%s failed: 0x%08lX", what, static_cast<unsigned long>(hr)));
    }
}

} // namespace NativeDock
