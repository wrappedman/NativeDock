#include "DockRenderer.h"

#include <algorithm>

namespace NativeDock {

namespace {
    constexpr float kIconSize = 48.0f;
    constexpr float kIconSpacing = 12.0f;
    constexpr float kPaddingX = 16.0f;
    constexpr float kPaddingY = 10.0f;
    constexpr float kCornerRadius = 18.0f;
}

DockRenderer::DockRenderer() {
    // Phase 1 placeholder icons to verify layout, DPI scaling, and Direct2D rendering
    m_items = {
        { L"F", D2D1::ColorF(0x2F80ED, 1.0f) },
        { L"B", D2D1::ColorF(0x27AE60, 1.0f) },
        { L"T", D2D1::ColorF(0x2D3436, 1.0f) },
        { L"M", D2D1::ColorF(0xE84393, 1.0f) },
        { L"S", D2D1::ColorF(0x636E72, 1.0f) }
    };
}

DockRenderer::~DockRenderer() {
    DiscardDeviceResources();
}

bool DockRenderer::Initialize(HWND hwnd) {
    m_hwnd = hwnd;
    UINT dpi = GetDpiForWindow(hwnd);
    m_dpiScale = static_cast<float>(dpi) / 96.0f;
    return CreateDeviceIndependentResources();
}

bool DockRenderer::CreateDeviceIndependentResources() {
    HRESULT hr = D2D1CreateFactory(
        D2D1_FACTORY_TYPE_SINGLE_THREADED,
        m_d2dFactory.GetAddressOf()
    );
    if (FAILED(hr)) {
        return false;
    }

    hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(m_dwriteFactory.GetAddressOf())
    );
    if (FAILED(hr)) {
        return false;
    }

    hr = m_dwriteFactory->CreateTextFormat(
        L"Segoe UI",
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        20.0f,
        L"en-US",
        m_textFormat.GetAddressOf()
    );
    if (FAILED(hr)) {
        return false;
    }

    m_textFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    m_textFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    return true;
}

bool DockRenderer::CreateDeviceResources() {
    if (m_renderTarget) {
        return true;
    }

    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(
        static_cast<UINT32>(rc.right - rc.left),
        static_cast<UINT32>(rc.bottom - rc.top)
    );

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
    );

    HRESULT hr = m_d2dFactory->CreateHwndRenderTarget(
        rtProps,
        D2D1::HwndRenderTargetProperties(m_hwnd, size),
        m_renderTarget.GetAddressOf()
    );

    if (SUCCEEDED(hr)) {
        m_renderTarget->SetDpi(96.0f, 96.0f);
    }

    return SUCCEEDED(hr);
}

void DockRenderer::DiscardDeviceResources() {
    m_renderTarget.Reset();
}

void DockRenderer::Resize(UINT width, UINT height) {
    m_width = width;
    m_height = height;
    UINT dpi = GetDpiForWindow(m_hwnd);
    m_dpiScale = static_cast<float>(dpi) / 96.0f;

    if (m_renderTarget) {
        m_renderTarget->Resize(D2D1::SizeU(width, height));
    }
}

void DockRenderer::SetHoveredIndex(int index) {
    if (m_hoveredIndex != index) {
        m_hoveredIndex = index;
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

int DockRenderer::HitTest(float x, float y) const {
    const float iconSize = kIconSize * m_dpiScale;
    const float spacing = kIconSpacing * m_dpiScale;
    const float padX = kPaddingX * m_dpiScale;
    const float padY = kPaddingY * m_dpiScale;

    if (y < padY || y > padY + iconSize) {
        return -1;
    }

    for (size_t i = 0; i < m_items.size(); ++i) {
        float left = padX + static_cast<float>(i) * (iconSize + spacing);
        float right = left + iconSize;
        if (x >= left && x <= right) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

float DockRenderer::GetDesiredWidth(float dpiScale) const {
    const size_t count = m_items.empty() ? 1 : m_items.size();
    return (kPaddingX * 2.0f + static_cast<float>(count) * kIconSize +
            static_cast<float>(count - 1) * kIconSpacing) * dpiScale;
}

float DockRenderer::GetDesiredHeight(float dpiScale) const {
    return (kPaddingY * 2.0f + kIconSize) * dpiScale;
}

void DockRenderer::Render() {
    if (!CreateDeviceResources()) {
        return;
    }

    m_renderTarget->BeginDraw();
    m_renderTarget->Clear(D2D1::ColorF(0, 0, 0, 0));

    const float w = static_cast<float>(m_width);
    const float h = static_cast<float>(m_height);
    const float radius = kCornerRadius * m_dpiScale;

    // Dock pill background
    D2D1_ROUNDED_RECT bgRect = D2D1::RoundedRect(
        D2D1::RectF(1.0f, 1.0f, w - 1.0f, h - 1.0f),
        radius,
        radius
    );

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush;
    m_renderTarget->CreateSolidColorBrush(
        D2D1::ColorF(0.14f, 0.15f, 0.18f, 0.72f),
        bgBrush.GetAddressOf()
    );
    if (bgBrush) {
        m_renderTarget->FillRoundedRectangle(bgRect, bgBrush.Get());
    }

    // Subtle glass border
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
    m_renderTarget->CreateSolidColorBrush(
        D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.22f),
        borderBrush.GetAddressOf()
    );
    if (borderBrush) {
        m_renderTarget->DrawRoundedRectangle(bgRect, borderBrush.Get(), 1.0f * m_dpiScale);
    }

    // Render icons
    const float iconSize = kIconSize * m_dpiScale;
    const float spacing = kIconSpacing * m_dpiScale;
    const float padX = kPaddingX * m_dpiScale;
    const float padY = kPaddingY * m_dpiScale;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> iconBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hoverBrush;
    m_renderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), textBrush.GetAddressOf());
    m_renderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f), hoverBrush.GetAddressOf());

    for (size_t i = 0; i < m_items.size(); ++i) {
        const bool isHovered = (static_cast<int>(i) == m_hoveredIndex);
        const float scale = isHovered ? 1.08f : 1.0f;
        const float drawnSize = iconSize * scale;
        const float offset = (drawnSize - iconSize) * 0.5f;

        const float x = padX + static_cast<float>(i) * (iconSize + spacing) - offset;
        const float y = padY - offset;

        D2D1_RECT_F iconRect = D2D1::RectF(x, y, x + drawnSize, y + drawnSize);
        D2D1_ROUNDED_RECT roundedIcon = D2D1::RoundedRect(
            iconRect,
            12.0f * m_dpiScale,
            12.0f * m_dpiScale
        );

        m_renderTarget->CreateSolidColorBrush(m_items[i].accentColor, iconBrush.GetAddressOf());
        if (iconBrush) {
            m_renderTarget->FillRoundedRectangle(roundedIcon, iconBrush.Get());
        }

        if (isHovered && hoverBrush) {
            m_renderTarget->DrawRoundedRectangle(roundedIcon, hoverBrush.Get(), 2.0f * m_dpiScale);
        }

        if (textBrush && m_textFormat) {
            m_renderTarget->DrawTextW(
                m_items[i].label.c_str(),
                static_cast<UINT32>(m_items[i].label.length()),
                m_textFormat.Get(),
                iconRect,
                textBrush.Get()
            );
        }
    }

    HRESULT hr = m_renderTarget->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
    }
}

} // namespace NativeDock
