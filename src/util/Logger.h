#pragma once

#include <string>
#include <filesystem>

namespace NativeDock {

// Very small thread-safe file logger. Every line is opened/appended/closed (i.e. flushed)
// immediately, so the file is complete even if the process is killed or crashes.
//
// Location: next to NativeDock.exe (nativedock.log). If that folder is not writable the
// log falls back to %LOCALAPPDATA%\NativeDock\nativedock.log. The file is truncated at
// startup when it exceeds ~256 KB, and every launch starts with a "---- NativeDock started"
// header, so several runs can be read in sequence.
//
// Startup tracing: Step() numbers and timestamps each startup step (written to the log and
// remembered); StartWatchdog() runs a thread that reports the last step reached when no
// further step has been logged for 4 s - i.e. exactly "where did it get stuck?".
class Logger {
public:
    static bool InitDefault();                           // next to the exe (fallback: %LOCALAPPDATA%)
    static void Init(const std::filesystem::path& dir);  // explicit directory
    static void Shutdown();
    static std::filesystem::path Path();

    static void Info(const std::string& msg);
    static void Warn(const std::string& msg);
    static void Error(const std::string& msg);

    static void Info(const std::wstring& msg)  { Info(Wide(msg)); }
    static void Warn(const std::wstring& msg)  { Warn(Wide(msg)); }
    static void Error(const std::wstring& msg) { Error(Wide(msg)); }

    static void Hr(const char* what, long hr);  // logs a warning when hr is a failure

    // Startup trace -------------------------------------------------------------------
    static void Step(const wchar_t* name);   // "[step N +Tms] name"
    static void StartWatchdog();             // report the last step if startup stalls
    static void StopWatchdog();              // startup finished (message loop running)
    static std::wstring LastStep();
    static std::wstring LastStepUnsafe();      // no locking: for the unhandled-exception filter

private:
    static std::string Wide(const std::wstring& w);
    static void Begin();                                                   // g_mutex already held
    static void Write(const char* level, const std::string& msg);
    static void WriteLocked(const char* level, const std::string& msg);  // g_mutex already held
};

} // namespace NativeDock

#define ND_LOGI(msg) ::NativeDock::Logger::Info(msg)
#define ND_LOGW(msg) ::NativeDock::Logger::Warn(msg)
#define ND_LOGE(msg) ::NativeDock::Logger::Error(msg)
#define ND_LOGHR(what, hr) ::NativeDock::Logger::Hr(what, static_cast<long>(hr))
#define ND_STEP(name) ::NativeDock::Logger::Step(name)
