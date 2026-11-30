#include "app/ApplicationCore.h"

#include <windows.h>

int WINAPI wWinMain(
    _In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE /*hPrevInstance*/,
    _In_ LPWSTR /*lpCmdLine*/,
    _In_ int /*nCmdShow*/
) {
    NativeDock::ApplicationCore app(hInstance);
    if (!app.Initialize()) {
        return 1;
    }

    return app.Run();
}
