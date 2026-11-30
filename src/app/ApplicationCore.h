#pragma once

#include "common/WinCompat.h"

#include <memory>
#include <string>

namespace NativeDock {

class DockWindow;
class ConfigManager;

// Owns COM/OLE initialisation, the configuration, the single-instance mutex and
// the dock window; runs the message loop.
class ApplicationCore {
public:
    ApplicationCore(HINSTANCE hInstance, const std::wstring& commandLine);
    ~ApplicationCore();

    ApplicationCore(const ApplicationCore&) = delete;
    ApplicationCore& operator=(const ApplicationCore&) = delete;

    int Run();          // full lifetime: parse args -> init -> message loop -> shutdown

private:
    bool ParseArguments();
    bool Initialize();
    int  MessageLoop();
    void Shutdown();
    static int Usage();

    HINSTANCE m_hInstance = nullptr;
    std::wstring m_commandLine;
    std::wstring m_configDir;
    bool m_exitRunning = false;
    bool m_safeMode = false;      // --safe: opaque window, no blur/click-through/auto-hide
    std::wstring m_renderMode;    // --render=<auto|hwnd|discard|dcomp|opaque>
    bool m_comInitialized = false;
    HANDLE m_mutex = nullptr;
    std::unique_ptr<ConfigManager> m_config;
    std::unique_ptr<DockWindow> m_dockWindow;
};

} // namespace NativeDock
