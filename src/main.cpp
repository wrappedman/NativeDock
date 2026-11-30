#include "common/WinCompat.h"
#include "app/ApplicationCore.h"

#include <string>

// WinMain: GUI entry point (SUBSYSTEM:WINDOWS). The command line is read as UTF-16 via
// GetCommandLineW() - the LPSTR lpCmdLine parameter would be ANSI-only.
int WINAPI WinMain(
    _In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE /*hPrevInstance*/,
    _In_ LPSTR /*lpCmdLine*/,
    _In_ int /*nCmdShow*/
) {
    const std::wstring cmdLine = GetCommandLineW() ? GetCommandLineW() : L"";
    NativeDock::ApplicationCore app(hInstance, cmdLine);
    return app.Run();
}
