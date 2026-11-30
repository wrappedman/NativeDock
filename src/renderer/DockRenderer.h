#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <string>
#include <vector>

namespace NativeDock {

struct DockIconItem {
    std::wstring label;
    D2D1_COLOR_F accentColor;
};

class DockRenderer {
public:
    DockRenderer();
    ~DockRenderer();

    DockRenderer(const DockRenderer&) = delete;
    DockRenderer& operator=(const DockRenderer&) = delete;

    bool Initialize(HWND hwnd);
    void Resize(UINT width, UINT height);
    void Render();
    void SetHoveredIndex(int index);
    int HitTest(float x, float y) const;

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

    std::vector<DockIconItem> m_items;

    Microsoft::WRL::ComPtr<ID2D1Factory> m_d2dFactory;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> m_renderTarget;
    Microsoft::WRL::ComPtr<IDWriteFactory> m_dwriteFactory;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_textFormat;
};

} // namespace NativeDock
