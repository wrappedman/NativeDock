#pragma once
// Pre-Windows.h compatibility defines. Include this BEFORE <windows.h> in every
// translation unit so that the Windows 10 SDK surface we rely on is always
// available regardless of the toolchain's default _WIN32_WINNT.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
// Windows 10 (1703+) — needed for Per-Monitor V2 DPI, DWM corner preference, etc.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000004
#endif
#ifndef _WIN32_IE
#define _WIN32_IE 0x0A00   // Common Controls (commctrl.h) macros
#endif
// Note: DWMWA_USE_IMMERSIVE_DARK_MODE is an enum value on recent SDKs (20) and absent on
// older ones — SettingsWindow.cpp uses the numeric constant 20 so it compiles everywhere.
// SetWindowDisplayAffinity value introduced in Windows 10 2004.
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

#include <windows.h>
