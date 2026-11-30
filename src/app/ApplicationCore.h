#pragma once

#include <windows.h>
#include <memory>

namespace NativeDock {

class DockWindow;

class ApplicationCore {
public:
    explicit ApplicationCore(HINSTANCE hInstance);
    ~ApplicationCore();

    ApplicationCore(const ApplicationCore&) = delete;
    ApplicationCore& operator=(const ApplicationCore&) = delete;

    bool Initialize();
    int Run();
    void Shutdown();

private:
    HINSTANCE m_hInstance = nullptr;
    bool m_comInitialized = false;
    std::unique_ptr<DockWindow> m_dockWindow;
};

} // namespace NativeDock
