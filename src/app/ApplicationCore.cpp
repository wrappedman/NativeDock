#include "ApplicationCore.h"
#include "../window/DockWindow.h"

#include <objbase.h>

namespace NativeDock {

ApplicationCore::ApplicationCore(HINSTANCE hInstance)
    : m_hInstance(hInstance) {
}

ApplicationCore::~ApplicationCore() {
    Shutdown();
}

bool ApplicationCore::Initialize() {
    // Enable Per-Monitor DPI Awareness V2
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Initialize COM for future Shell/Shortcut operations
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (SUCCEEDED(hr)) {
        m_comInitialized = true;
    }

    m_dockWindow = std::make_unique<DockWindow>(m_hInstance);
    if (!m_dockWindow->Create()) {
        return false;
    }

    m_dockWindow->Show();
    return true;
}

int ApplicationCore::Run() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void ApplicationCore::Shutdown() {
    m_dockWindow.reset();

    if (m_comInitialized) {
        CoUninitialize();
        m_comInitialized = false;
    }
}

} // namespace NativeDock
