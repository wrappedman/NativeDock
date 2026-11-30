#include "common/WinCompat.h"
#include "util/Logger.h"
#include "util/StringUtils.h"

#include <shlobj.h>

#include <atomic>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <system_error>

namespace NativeDock {

namespace {
    std::mutex g_mutex;
    std::filesystem::path g_logPath;

    // Startup trace bookkeeping.
    ULONGLONG g_t0 = 0;                        // GetTickCount64() when the log was opened
    unsigned  g_stepSeq = 0;
    std::wstring g_stepName;
    wchar_t g_stepBuf[96]{};                   // lock-free copy for the crash handler
    ULONGLONG g_stepTick = 0;                  // when the last step was logged (0 = none)

    // Watchdog: reports the last startup step when nothing happens for a while.
    // Plain CreateThread (no std::thread): works with every w64devkit / mingw-w64 build.
    std::atomic<bool> g_watchdogStop{false};
    HANDLE g_watchdog = nullptr;
    unsigned g_watchdogReports = 0;
    ULONGLONG g_lastReportTick = 0;

    std::filesystem::path LocalAppDataLog() {
        PWSTR p = nullptr;
        std::filesystem::path dir;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) {
            dir = std::filesystem::path(p) / L"NativeDock";
            CoTaskMemFree(p);
        } else {
            dir = ExecutableDirectory() / L"NativeDockData";
        }
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return dir / L"nativedock.log";
    }

    // Can we append to this file? (Program Files etc. are read-only for normal users.)
    bool TryOpen(const std::filesystem::path& p) {
        if (p.empty()) return false;
        FILE* f = nullptr;
        if (_wfopen_s(&f, p.c_str(), L"a") != 0 || !f) return false;
        std::fclose(f);
        return true;
    }

    std::string Elapsed() {
        return std::to_string(static_cast<unsigned long>(GetTickCount64() - g_t0)) + "ms";
    }

    // Requires g_mutex. Appends one line and closes the file (= flush).
    void RawWrite(const char* level, const std::string& msg) {
        if (g_logPath.empty()) return;
        FILE* f = nullptr;
        if (_wfopen_s(&f, g_logPath.c_str(), L"a") != 0 || !f) return;
        SYSTEMTIME st{};
        GetLocalTime(&st);
        std::fprintf(f, "[%02u:%02u:%02u.%03u] %-5s %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, level, msg.c_str());
        std::fclose(f);
    }

    // Requires g_mutex. The mutex is *not* reentrant: never call Write() from here.
    DWORD WINAPI WatchdogMain(LPVOID) {
        while (!g_watchdogStop.load()) {
            Sleep(500);
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_watchdogStop.load()) break;
            if (g_logPath.empty() || g_stepTick == 0) continue;
            const ULONGLONG now = GetTickCount64();
            const ULONGLONG idleMs = now - g_stepTick;
            if (idleMs < 4000 || g_watchdogReports >= 6 || now - g_lastReportTick < 5000) continue;
            ++g_watchdogReports;
            g_lastReportTick = now;
            RawWrite("WARN", "watchdog: no startup progress for " +
                                std::to_string(static_cast<unsigned long>(idleMs)) + "ms - last step [" +
                                std::to_string(g_stepSeq) + "] " + WideToUtf8(g_stepName));
        }
        return 0;
    }
}

std::string Logger::Wide(const std::wstring& w) { return WideToUtf8(w); }

void Logger::WriteLocked(const char* level, const std::string& msg) {
    RawWrite(level, msg);
}

void Logger::Write(const char* level, const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_mutex);
    WriteLocked(level, msg);
}

// Call with g_mutex held.
void Logger::Begin() {
    std::error_code ec;
    if (std::filesystem::file_size(g_logPath, ec) > 256 * 1024 && !ec) {
        std::filesystem::remove(g_logPath, ec);
    }
    g_t0 = GetTickCount64();
    g_stepSeq = 0;
    g_stepTick = 0;
    g_watchdogReports = 0;
    g_lastReportTick = 0;
    WriteLocked("INFO", "---- NativeDock started (pid " + std::to_string(static_cast<unsigned long>(GetCurrentProcessId())) +
                        ", log: " + WideToUtf8(g_logPath.wstring()) + ") ----");
}

bool Logger::InitDefault() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_logPath.clear();
    std::filesystem::path p;
    if (!ExecutableDirectory().empty()) p = ExecutableDirectory() / L"nativedock.log";
    if (!TryOpen(p)) {
        p = LocalAppDataLog();
        if (!TryOpen(p)) return false;
    }
    g_logPath = p;
    Begin();
    return true;
}

void Logger::Init(const std::filesystem::path& dir) {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    g_logPath = dir / L"nativedock.log";
    if (!TryOpen(g_logPath)) { g_logPath.clear(); return; }
    Begin();
}

std::filesystem::path Logger::Path() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_logPath;
}

void Logger::Shutdown() {
    StopWatchdog();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_logPath.clear();
}

void Logger::Info(const std::string& msg)  { Write("INFO", msg); }
void Logger::Warn(const std::string& msg)  { Write("WARN", msg); }
void Logger::Error(const std::string& msg) { Write("ERROR", msg); }

void Logger::Hr(const char* what, long hr) {
    if (hr < 0) {
        Write("WARN", FormatA("%s failed: 0x%08lX", what, static_cast<unsigned long>(hr)));
    }
}

void Logger::Step(const wchar_t* name) {
    std::lock_guard<std::mutex> lock(g_mutex);
    ++g_stepSeq;
    g_stepName = name ? name : L"";
    wcsncpy(g_stepBuf, g_stepName.c_str(), 95);
    g_stepBuf[95] = 0;
    g_stepTick = GetTickCount64();
    WriteLocked("INFO", "[step " + std::to_string(g_stepSeq) + " +" + Elapsed() + "] " + WideToUtf8(g_stepName));
}

std::wstring Logger::LastStep() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_stepName;
}

std::wstring Logger::LastStepUnsafe() {
    return g_stepBuf;   // no lock: safe to call from an exception filter
}

void Logger::StartWatchdog() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_watchdog) return;
    g_watchdogStop = false;
    // The thread only ever touches the logger statics, which outlive it (stopped in Shutdown).
    g_watchdog = CreateThread(nullptr, 0, WatchdogMain, nullptr, 0, nullptr);
}

void Logger::StopWatchdog() {
    HANDLE h = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        h = g_watchdog;
        g_watchdog = nullptr;
    }
    g_watchdogStop = true;
    if (h) {
        WaitForSingleObject(h, 2000);   // the loop checks the flag twice a second
        CloseHandle(h);
    }
}

} // namespace NativeDock
