#include "common/WinCompat.h"
#include "app/ApplicationCore.h"
#include "config/ConfigManager.h"
#include "util/Logger.h"
#include "util/StringUtils.h"
#include "window/DockWindow.h"

#include <ole2.h>
#include <shellapi.h>

namespace NativeDock {

ApplicationCore::ApplicationCore(HINSTANCE hInstance, const std::wstring& commandLine)
    : m_hInstance(hInstance), m_commandLine(commandLine) {
}

ApplicationCore::~ApplicationCore() {
    Shutdown();
}

int ApplicationCore::Usage() {
    MessageBoxW(nullptr,
        L"NativeDock\n\n"
        L"Usage: NativeDock.exe [options]\n\n"
        L"  --config <dir>   use <dir> instead of %LOCALAPPDATA%\\NativeDock\n"
        L"  --exit           ask the running instance to quit\n"
        L"  --help           show this message",
        L"NativeDock", MB_OK | MB_ICONINFORMATION);
    return 0;
}

bool ApplicationCore::ParseArguments() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(m_commandLine.c_str(), &argc);
    if (!argv) return true;
    bool ok = true;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--exit" || a == L"-exit") {
            m_exitRunning = true;
        } else if ((a == L"--config" || a == L"-config") && i + 1 < argc) {
            m_configDir = ExpandEnv(argv[++i]);
        } else if (a == L"--help" || a == L"-h" || a == L"/?") {
            LocalFree(argv);
            Usage();
            return false;
        }
    }
    LocalFree(argv);
    return ok;
}

bool ApplicationCore::Initialize() {
    // Fallback in case the manifest is ignored; the manifest already requests Per-Monitor V2.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // OLE (not just COM): RegisterDragDrop requires OleInitialize.
    const HRESULT hr = OleInitialize(nullptr);
    if (FAILED(hr)) {
        ND_LOGE(Format(L"OleInitialize failed: 0x%08lX", static_cast<unsigned long>(hr)));
        return false;
    }
    m_comInitialized = true;

    // Single instance.
    m_mutex = CreateMutexW(nullptr, TRUE, L"Local\\NativeDock_SingleInstance");
    const bool alreadyRunning = (m_mutex && GetLastError() == ERROR_ALREADY_EXISTS);
    if (m_exitRunning) {
        // "--exit": ask the running instance to quit (its window class is unique), then leave.
        if (alreadyRunning) {
            if (HWND other = FindWindowW(L"NativeDockWindowClass", nullptr)) PostMessageW(other, WM_CLOSE, 0, 0);
        }
        return false;
    }
    if (alreadyRunning) {
        MessageBoxW(nullptr, L"NativeDock is already running.", L"NativeDock", MB_OK | MB_ICONINFORMATION);
        if (HWND other = FindWindowW(L"NativeDockWindowClass", nullptr)) {
            PostMessageW(other, WM_COMMAND, 41006 /* ID_SETTINGS */, 0);   // surface its settings dialog
        }
        return false;
    }
    if (!m_mutex) {
        ND_LOGW(L"CreateMutex failed - running without single-instance protection");
    }

    m_config = std::make_unique<ConfigManager>();
    if (!m_configDir.empty()) ConfigManager::SetBaseDirectoryOverride(m_configDir);
    Logger::Init(m_config->Directory());
    if (!m_config->Load()) {
        ND_LOGW(L"config.json was missing or corrupt - defaults written");
    }

    m_dockWindow = std::make_unique<DockWindow>(m_hInstance, *m_config);
    if (!m_dockWindow->Create()) {
        MessageBoxW(nullptr,
            L"NativeDock could not start: Direct2D / DirectWrite initialisation failed.\n"
            L"See nativedock.log in the configuration folder for details.",
            L"NativeDock", MB_OK | MB_ICONERROR);
        return false;
    }
    m_dockWindow->Show();
    return true;
}

int ApplicationCore::Run() {
    if (!ParseArguments()) return 0;
    if (!Initialize()) return m_exitRunning ? 0 : 1;

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (m_dockWindow && m_dockWindow->PreTranslateMessage(msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Shutdown();
    return static_cast<int>(msg.wParam);
}

void ApplicationCore::Shutdown() {
    m_dockWindow.reset();
    if (m_mutex) { CloseHandle(m_mutex); m_mutex = nullptr; }
    if (m_comInitialized) { OleUninitialize(); m_comInitialized = false; }
    Logger::Shutdown();
}

} // namespace NativeDock
