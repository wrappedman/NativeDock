#include "common/WinCompat.h"
#include "app/ApplicationCore.h"
#include "config/ConfigManager.h"
#include "util/Logger.h"
#include "util/Platform.h"
#include "util/StringUtils.h"
#include "renderer/DockRenderer.h"
#include "window/DockWindow.h"

#include <ole2.h>
#include <shellapi.h>

#include <iterator>

namespace NativeDock {

namespace {

// Every startup step is numbered and written to nativedock.log (next to the exe). The
// watchdog thread (Logger::StartWatchdog) reports the last step reached if startup stalls,
// and the filter below records a crash together with the step that was running.
LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep) {
    const DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    const void* addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    ND_LOGE(Format(L"CRASH: unhandled exception 0x%08lX at %p - last step: %ls",
                   static_cast<unsigned long>(code), addr, Logger::LastStepUnsafe().c_str()));
    return EXCEPTION_CONTINUE_SEARCH;   // let Windows' own crash reporting take over
}

std::wstring ExePath() {
    wchar_t buf[MAX_PATH * 2]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

} // namespace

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
        L"  --safe           diagnostic mode: opaque window, no blur / click-through / auto-hide\n"
        L"  --render <mode>  force the presentation path: auto (default), hwnd, discard, dcomp, layered, opaque\n"
        L"  --exit           ask the running instance to quit\n"
        L"  --help           show this message\n\n"
        L"Troubleshooting: nativedock.log is written next to NativeDock.exe.",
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
        } else if (a == L"--safe" || a == L"-safe") {
            m_safeMode = true;
        } else if ((a == L"--render" || a == L"-render") && i + 1 < argc) {
            m_renderMode = argv[++i];
        } else if (a.rfind(L"--render=", 0) == 0) {
            m_renderMode = a.substr(9);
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
    ND_STEP(L"SetProcessDpiAwarenessContext");
    // Fallback in case the manifest is ignored; the manifest already requests Per-Monitor V2.
    // (Fails harmlessly with ERROR_ACCESS_DENIED when the manifest already set it.)
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        ND_LOGI(L"per-monitor DPI awareness already set (manifest), error=" + std::to_wstring(GetLastError()));
    }

    // OLE (not just COM): RegisterDragDrop requires OleInitialize.
    ND_STEP(L"OleInitialize");
    const HRESULT hr = OleInitialize(nullptr);
    if (FAILED(hr)) {
        ND_LOGE(Format(L"OleInitialize failed: 0x%08lX", static_cast<unsigned long>(hr)));
        return false;
    }
    m_comInitialized = true;

    // Single instance.
    ND_STEP(L"single-instance mutex");
    m_mutex = CreateMutexW(nullptr, TRUE, L"Local\\NativeDock_SingleInstance");
    const bool alreadyRunning = (m_mutex && GetLastError() == ERROR_ALREADY_EXISTS);
    ND_LOGI(Format(L"mutex handle=%p, another instance=%ls, exitRequested=%ls, safeMode=%ls",
                   static_cast<void*>(m_mutex), alreadyRunning ? L"yes" : L"no",
                   m_exitRunning ? L"yes" : L"no", m_safeMode ? L"yes" : L"no"));
    if (m_exitRunning) {
        // "--exit": ask the running instance to quit (its window class is unique), then leave.
        if (alreadyRunning) {
            if (HWND other = FindWindowW(L"NativeDockWindowClass", nullptr)) PostMessageW(other, WM_CLOSE, 0, 0);
        }
        return false;
    }
    if (alreadyRunning) {
        MessageBoxW(nullptr,
            L"NativeDock is already running (see the icon next to the clock).\n\n"
            L"Close it first - tray icon, right click, Quit - or run  NativeDock.exe --exit.",
            L"NativeDock", MB_OK | MB_ICONINFORMATION);
        if (HWND other = FindWindowW(L"NativeDockWindowClass", nullptr)) {
            PostMessageW(other, WM_COMMAND, 41006 /* ID_SETTINGS */, 0);   // surface its settings dialog
        }
        return false;
    }
    if (!m_mutex) {
        ND_LOGW(L"CreateMutex failed - running without single-instance protection");
    }

    ND_STEP(L"load config.json");
    m_config = std::make_unique<ConfigManager>();
    if (!m_configDir.empty()) ConfigManager::SetBaseDirectoryOverride(m_configDir);
    const bool loaded = m_config->Load();
    ND_LOGI(Format(L"config: %ls (%ls), %u items, log: %ls",
                   m_config->FilePath().wstring().c_str(), loaded ? L"loaded" : L"defaults written",
                   static_cast<unsigned>(m_config->Items().size()), Logger::Path().wstring().c_str()));

    ND_STEP(L"DockWindow::Create");
    m_dockWindow = std::make_unique<DockWindow>(m_hInstance, *m_config);
    m_dockWindow->SetSafeMode(m_safeMode);
    if (!m_renderMode.empty()) {
        DockRenderer::SwapChainMode mode = DockRenderer::SwapChainMode::Auto;
        if (DockRenderer::ParseSwapChainMode(m_renderMode.c_str(), mode)) {
            m_dockWindow->SetPreferredSwapChain(mode);
        } else {
            ND_LOGW(L"unknown --render mode '" + m_renderMode + L"' (use auto, hwnd, discard, dcomp or opaque)");
        }
    }
    if (!m_dockWindow->Create()) {
        const std::wstring detail = m_dockWindow->StartupError();
        MessageBoxW(nullptr,
            (L"NativeDock could not create its window.\n\n" +
             (detail.empty() ? std::wstring(L"See the log for details.") : detail) +
             L"\n\nLog file:\n" + Logger::Path().wstring()).c_str(),
            L"NativeDock", MB_OK | MB_ICONERROR);
        return false;
    }

    ND_STEP(L"DockWindow::Show");
    m_dockWindow->Show();
    return true;
}

int ApplicationCore::MessageLoop() {
    ND_STEP(L"message loop running (waiting for the first frame)");
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (m_dockWindow && m_dockWindow->PreTranslateMessage(msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    ND_LOGI(Format(L"message loop ended (WM_QUIT wParam=%u) - shutting down", static_cast<unsigned>(msg.wParam)));
    return static_cast<int>(msg.wParam);
}

int ApplicationCore::Run() {
    // Very first thing: the log must exist before anything else can fail or stall.
    Logger::InitDefault();
    Logger::StartWatchdog();
    ND_STEP(L"WinMain");
    SetUnhandledExceptionFilter(CrashFilter);
    ND_LOGI(Format(L"exe: %ls", ExePath().c_str()));
    ND_LOGI(Format(L"Windows %ls%ls, pid %u, cmdline: %ls",
                   Platform::WindowsVersion().c_str(), Platform::IsRemoteSession() ? L" (remote session)" : L"",
                   static_cast<unsigned>(GetCurrentProcessId()), m_commandLine.c_str()));

    int rc = 0;
    if (!ParseArguments()) {
        rc = 0;
    } else if (!Initialize()) {
        rc = m_exitRunning ? 0 : 1;
        ND_LOGE(Format(L"initialisation failed (exit code %d) - see the steps above", rc));
    } else {
        rc = MessageLoop();
    }
    Shutdown();
    return rc;
}

void ApplicationCore::Shutdown() {
    if (m_dockWindow) ND_LOGI(L"shutting down: destroying the dock window");
    m_dockWindow.reset();
    if (m_mutex) { CloseHandle(m_mutex); m_mutex = nullptr; }
    if (m_comInitialized) { OleUninitialize(); m_comInitialized = false; }
    Logger::Shutdown();
}

} // namespace NativeDock
