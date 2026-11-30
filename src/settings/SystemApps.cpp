#include "settings/SystemApps.h"

namespace NativeDock {

const SystemApp kSystemApps[] = {
    { L"Start Menu",           L"special:start" },
    { L"Show Desktop",         L"special:showdesktop" },
    { L"Clock & Date",         L"special:clock" },
    { L"Settings",             L"ms-settings:" },
    { L"File Explorer",        L"special:explorer" },
    { L"This PC",              L"shell:MyComputerFolder" },
    { L"Recycle Bin",          L"shell:RecycleBinFolder" },
    { L"Network",              L"shell:NetworkFolder" },
    { L"Control Panel",        L"shell:ControlPanelFolder" },
    { L"Devices and Printers", L"shell:::{A8A91A66-3A7D-4424-8D24-04E180695C7A}" },
    { L"Fonts",                L"shell:Fonts" },
    { L"Task Manager",         L"special:taskmgr" },
    { L"Run",                  L"shell:::{2559a1f1-21d7-11d4-bdaf-00c04f60b9f0}" },   // the Run dialog
    { L"Notepad",              L"app:Microsoft.WindowsNotepad_8wekyb3d8bbwe!App" },
    { L"Calculator",           L"app:Microsoft.WindowsCalculator_8wekyb3d8bbwe!App" },
    { L"Snipping Tool",        L"app:Microsoft.ScreenSketch_8wekyb3d8bbwe!App" },
    { L"Photos",               L"app:Microsoft.Windows.Photos_8wekyb3d8bbwe!App" },
    { L"Paint",                L"app:Microsoft.Paint_8wekyb3d8bbwe!App" },
    { L"Terminal",             L"app:Microsoft.WindowsTerminal_8wekyb3d8bbwe!App" },
    { L"Microsoft Store",      L"ms-windows-store:" },
    { L"Microsoft Edge",       L"microsoft-edge:" },
    { L"Windows Security",     L"windowsdefender:" },
    { L"Registry Editor",      L"special:regedit" },
    { L"Character Map",        L"special:charmap" },
    { L"Command Prompt",       L"special:cmd" },
    { L"Windows PowerShell",   L"special:powershell" },
};

const SystemApp* SystemApps() { return kSystemApps; }
size_t SystemAppCount() { return sizeof(kSystemApps) / sizeof(kSystemApps[0]); }

} // namespace NativeDock
