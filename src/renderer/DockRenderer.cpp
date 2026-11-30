#include "DockRenderer.h"

#include <algorithm>

namespace NativeDock {

namespace {
    constexpr float kPadding = 14.0f;
    constexpr float kSeparatorThickness = 12.0f;
    constexpr float kTooltipArea = 28.0f;
}

DockRenderer::DockRenderer(ConfigManager& config, IconManager& iconMgr, AnimationEngine& anim, ProcessMonitor& procMon)
    : m_config(config)
    , m_iconMgr(iconMgr)
    , m_anim(anim)
    , m_procMon(procMon) {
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
    if (FAILED(hr)) return false;

    hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(m_dwriteFactory.GetAddressOf())
    );
    if (FAILED(hr)) return false;

    hr = m_dwriteFactory->CreateTextFormat(
        L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        18.0f, L"en-US", m_textFormat.GetAddressOf()
    );
    if (FAILED(hr)) return false;
    m_textFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    m_textFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    hr = m_dwriteFactory->CreateTextFormat(
        L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        12.0f, L"en-US", m_tooltipFormat.GetAddressOf()
    );
    if (FAILED(hr)) return false;
    m_tooltipFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    m_tooltipFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    return true;
}

bool DockRenderer::CreateDeviceResources() {
    if (m_renderTarget) return true;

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
    m_iconMgr.ClearCache();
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

std::vector<float> DockRenderer::GetIconCenters() const {
    const auto& s = m_config.GetSettings();
    const auto& items = m_config.GetItems();
    const bool vertical = (s.position != DockPosition::Bottom);

    const float iconSize = s.iconSize * m_dpiScale;
    const float spacing = s.iconSpacing * m_dpiScale;
    const float pad = kPadding * m_dpiScale;
    const float sepW = kSeparatorThickness * m_dpiScale;

    std::vector<float> centers;
    centers.reserve(items.size());

    float cursor = pad;
    for (size_t i = 0; i < items.size(); ++i) {
        float itemLen = items[i].isSeparator ? sepW : iconSize;
        centers.push_back(cursor + itemLen * 0.5f);
        cursor += itemLen + (i + 1 < items.size() ? spacing : 0.0f);
    }
    (void)vertical;
    return centers;
}

int DockRenderer::HitTest(float x, float y) const {
    const auto& s = m_config.GetSettings();
    const auto& items = m_config.GetItems();
    const bool vertical = (s.position != DockPosition::Bottom);

    const float iconSize = s.iconSize * m_dpiScale;
    const float spacing = s.iconSpacing * m_dpiScale;
    const float pad = kPadding * m_dpiScale;
    const float sepW = kSeparatorThickness * m_dpiScale;
    const float topOffset = vertical ? 0.0f : (kTooltipArea * m_dpiScale);

    if (!vertical) {
        if (y < topOffset + pad || y > topOffset + pad + iconSize * s.maxMagnification) {
            return -1;
        }
    }

    float cursor = pad;
    for (size_t i = 0; i < items.size(); ++i) {
        float itemLen = items[i].isSeparator ? sepW : iconSize;
        float pos = vertical ? y : x;
        if (pos >= cursor && pos <= cursor + itemLen) {
            return static_cast<int>(i);
        }
        cursor += itemLen + spacing;
    }
    return -1;
}

float DockRenderer::GetDesiredWidth(float dpiScale) const {
    const auto& s = m_config.GetSettings();
    const auto& items = m_config.GetItems();

    if (s.position != DockPosition::Bottom) {
        return (kPadding * 2.0f + s.iconSize * 1.15f) * dpiScale;
    }

    float total = kPadding * 2.0f;
    for (size_t i = 0; i < items.size(); ++i) {
        total += items[i].isSeparator ? kSeparatorThickness : s.iconSize;
        if (i + 1 < items.size()) total += s.iconSpacing;
    }
    return std::max(total, s.minDockLength) * dpiScale;
}

float DockRenderer::GetDesiredHeight(float dpiScale) const {
    const auto& s = m_config.GetSettings();
    const auto& items = m_config.GetItems();

    if (s.position == DockPosition::Bottom) {
        return (kTooltipArea + kPadding * 2.0f + s.iconSize) * dpiScale;
    }

    float total = kPadding * 2.0f;
    for (size_t i = 0; i < items.size(); ++i) {
        total += items[i].isSeparator ? kSeparatorThickness : s.iconSize;
        if (i + 1 < items.size()) total += s.iconSpacing;
    }
    return std::max(total, s.minDockLength) * dpiScale;
}

void DockRenderer::Render() {
    if (!CreateDeviceResources()) return;

    const auto& s = m_config.GetSettings();
    const auto& items = m_config.GetItems();
    const bool vertical = (s.position != DockPosition::Bottom);

    m_renderTarget->BeginDraw();
    m_renderTarget->Clear(D2D1::ColorF(0, 0, 0, 0));

    const float w = static_cast<float>(m_width);
    const float h = static_cast<float>(m_height);
    const float topOffset = vertical ? 0.0f : (kTooltipArea * m_dpiScale);
    const float radius = s.cornerRadius * m_dpiScale;

    // Dock pill background
    D2D1_ROUNDED_RECT bgRect = D2D1::RoundedRect(
        D2D1::RectF(1.0f, topOffset + 1.0f, w - 1.0f, h - 1.0f),
        radius, radius
    );

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush;
    D2D1_COLOR_F bgColor = s.darkMode
        ? D2D1::ColorF(0.11f, 0.12f, 0.15f, s.backgroundOpacity)
        : D2D1::ColorF(0.94f, 0.95f, 0.97f, s.backgroundOpacity);
    m_renderTarget->CreateSolidColorBrush(bgColor, bgBrush.GetAddressOf());
    if (bgBrush) {
        m_renderTarget->FillRoundedRectangle(bgRect, bgBrush.Get());
    }

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBrush;
    D2D1_COLOR_F borderColor = s.darkMode
        ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f)
        : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.14f);
    m_renderTarget->CreateSolidColorBrush(borderColor, borderBrush.GetAddressOf());
    if (borderBrush) {
        m_renderTarget->DrawRoundedRectangle(bgRect, borderBrush.Get(), 1.0f * m_dpiScale);
    }

    const float iconSize = s.iconSize * m_dpiScale;
    const float spacing = s.iconSpacing * m_dpiScale;
    const float pad = kPadding * m_dpiScale;
    const float sepW = kSeparatorThickness * m_dpiScale;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> sepBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fallbackBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dotBrush;

    m_renderTarget->CreateSolidColorBrush(
        s.darkMode ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.25f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.18f),
        sepBrush.GetAddressOf()
    );
    m_renderTarget->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.45f, 0.85f, 1.0f), fallbackBrush.GetAddressOf());
    m_renderTarget->CreateSolidColorBrush(
        s.darkMode ? D2D1::ColorF(D2D1::ColorF::White) : D2D1::ColorF(0.12f, 0.12f, 0.14f, 1.0f),
        textBrush.GetAddressOf()
    );
    m_renderTarget->CreateSolidColorBrush(
        s.darkMode ? D2D1::ColorF(0.95f, 0.95f, 0.95f, 0.92f) : D2D1::ColorF(0.20f, 0.20f, 0.24f, 0.85f),
        dotBrush.GetAddressOf()
    );

    float cursor = pad;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        if (item.isSeparator) {
            if (sepBrush) {
                if (!vertical) {
                    float sx = cursor + sepW * 0.5f;
                    m_renderTarget->DrawLine(
                        D2D1::Point2F(sx, topOffset + pad + 4.0f),
                        D2D1::Point2F(sx, h - pad - 4.0f),
                        sepBrush.Get(),
                        1.5f * m_dpiScale
                    );
                } else {
                    float sy = cursor + sepW * 0.5f;
                    m_renderTarget->DrawLine(
                        D2D1::Point2F(pad + 4.0f, sy),
                        D2D1::Point2F(w - pad - 4.0f, sy),
                        sepBrush.Get(),
                        1.5f * m_dpiScale
                    );
                }
            }
            cursor += sepW + spacing;
            continue;
        }

        float scale = m_anim.GetScale(i);
        float bounce = m_anim.GetBounceOffset(i) * m_dpiScale;
        float drawnSize = iconSize * scale;
        float extra = (drawnSize - iconSize);

        float x = vertical ? (pad - extra * 0.5f) : (cursor);
        float y = vertical ? (cursor) : (topOffset + pad - extra * 0.85f - bounce);

        D2D1_RECT_F iconRect = D2D1::RectF(x, y, x + drawnSize, y + drawnSize);

        const std::wstring& iconPath = item.customIconPath.empty() ? item.targetPath : item.customIconPath;
        ID2D1Bitmap* bmp = m_iconMgr.GetIconBitmap(m_renderTarget.Get(), iconPath);

        if (bmp) {
            m_renderTarget->DrawBitmap(bmp, iconRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(iconRect, 10.0f * m_dpiScale, 10.0f * m_dpiScale);
            if (fallbackBrush) m_renderTarget->FillRoundedRectangle(rr, fallbackBrush.Get());
            if (textBrush && m_textFormat && !item.name.empty()) {
                std::wstring initial = item.name.substr(0, 1);
                m_renderTarget->DrawTextW(initial.c_str(), 1, m_textFormat.Get(), iconRect, textBrush.Get());
            }
        }

        // Running indicator dot
        if (s.showRunningIndicators && m_procMon.IsTargetRunning(item.targetPath) && dotBrush) {
            float dotR = 2.5f * m_dpiScale;
            float cx = vertical ? (w - 6.0f * m_dpiScale) : (cursor + iconSize * 0.5f);
            float cy = vertical ? (cursor + iconSize * 0.5f) : (h - 5.0f * m_dpiScale);
            m_renderTarget->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), dotR, dotR), dotBrush.Get());
        }

        // Hover tooltip (Bottom dock)
        if (s.enableTooltips && !vertical && static_cast<int>(i) == m_hoveredIndex && !item.name.empty() && m_tooltipFormat) {
            float tipW = std::max(80.0f, static_cast<float>(item.name.size()) * 7.5f + 16.0f) * m_dpiScale;
            float tipH = 22.0f * m_dpiScale;
            float cx = cursor + iconSize * 0.5f;
            float tx = std::clamp(cx - tipW * 0.5f, 2.0f, w - tipW - 2.0f);
            float ty = 2.0f;

            D2D1_ROUNDED_RECT tipRect = D2D1::RoundedRect(
                D2D1::RectF(tx, ty, tx + tipW, ty + tipH),
                6.0f * m_dpiScale, 6.0f * m_dpiScale
            );
            if (bgBrush) m_renderTarget->FillRoundedRectangle(tipRect, bgBrush.Get());
            if (textBrush) {
                m_renderTarget->DrawTextW(
                    item.name.c_str(),
                    static_cast<UINT32>(item.name.size()),
                    m_tooltipFormat.Get(),
                    tipRect.rect,
                    textBrush.Get()
                );
            }
        }

        cursor += drawnSize + spacing;
    }

    HRESULT hr = m_renderTarget->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
    }
}

} // namespace NativeDock
