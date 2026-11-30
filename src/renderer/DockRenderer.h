#pragma once

#include "../config/ConfigManager.h"
#include "../icons/IconManager.h"
#include "../animation/AnimationEngine.h"
#include "../process/ProcessMonitor.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <vector>

namespace NativeDock {

class DockRenderer {
public:
    DockRenderer(ConfigManager& config, IconManager& iconMgr, AnimationEngine& anim, ProcessMonitor& procMon);
    ~DockRenderer();

    DockRenderer(const DockRenderer&) = delete;
    DockRenderer& operator=(const DockRenderer&) = delete;

    bool Initialize(HWND hwnd);
    void Resize(UINT width, UINT height);
    void Render();

    void SetHoveredIndex(int index);
    int GetHoveredIndex() const { return m_hoveredIndex; }
    int HitTest(float x, float y) const;
    std::vector<float> GetIconCenters() const;

    float GetDesiredWidth(float dpiScale) const;
    float GetDesiredHeight(float dpiScale) const;

private:
    bool CreateDeviceIndependentResources();
    bool CreateDeviceResources();
    void DiscardDeviceResources();

    HWND m_hwnd = nullptr;
    UINT m_width = 0;
    UINT m_height = 0;
    float m_dpiScale = 1.0f;
    int m_hoveredIndex = -1;

    ConfigManager& m_config;
    IconManager& m_iconMgr;
    AnimationEngine& m_anim;
    ProcessMonitor& m_procMon;

    Microsoft::WRL::ComPtr<ID2D1Factory> m_d2dFactory;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> m_renderTarget;
    Microsoft::WRL::ComPtr<IDWriteFactory> m_dwriteFactory;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_textFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_tooltipFormat;
};

} // namespace NativeDock
