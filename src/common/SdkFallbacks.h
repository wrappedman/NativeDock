#pragma once
// Post-Windows.h fallbacks. Include AFTER <windows.h> / <dwmapi.h> (every TU includes
// common/WinCompat.h first, which pulls in <windows.h>).
//
// Older MinGW-w64 releases (shipped with early w64devkit builds) lack the Windows 11 DWM
// attributes; define the constants so the sources compile with those toolchains too.

#include "common/WinCompat.h"
#include <dwmapi.h>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
// DWM_WINDOW_CORNER_PREFERENCE values (the enum may exist without these names on old headers)
#ifndef DWMWCP_DEFAULT
#define DWMWCP_DEFAULT     0
#endif
#ifndef DWMWCP_DONOTROUND
#define DWMWCP_DONOTROUND  1
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND       2
#endif
#ifndef DWMWCP_ROUNDSMALL
#define DWMWCP_ROUNDSMALL  3
#endif
// DWMWA_* may be enumerators rather than macros: only define the ones that cannot be detected
// with #ifndef when they are known to be missing (older MinGW-w64). The values below match the SDK.

#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_COLOR_NONE
#define DWMWA_COLOR_NONE 0xFFFFFFFE
#endif
#ifndef DWMWA_COLOR_DEFAULT
#define DWMWA_COLOR_DEFAULT 0xFFFFFFFF
#endif
#ifndef WS_EX_NOREDIRECTIONBITMAP
#define WS_EX_NOREDIRECTIONBITMAP 0x00200000
#endif
