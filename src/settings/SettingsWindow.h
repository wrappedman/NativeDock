#pragma once

#include "../config/ConfigManager.h"
#include <windows.h>
#include <functional>

namespace NativeDock {

class SettingsWindow {
public:
    using ApplyCallback = std::function<void()>;

    SettingsWindow(HINSTANCE hInstance, ConfigManager& config, ApplyCallback onApply);
    ~SettingsWindow();

    void Show(HWND parent);

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls();
    void LoadFromConfig();
    void SaveToConfig();
    void SetStartupWithWindows(bool enable);

    HINSTANCE m_hInstance = nullptr;
    ConfigManager& m_config;
    ApplyCallback m_onApply;
    HWND m_hwnd = nullptr;
    HFONT m_font = nullptr;
};

} // namespace NativeDock
