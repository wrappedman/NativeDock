#pragma once

#include "common/WinCompat.h"

#include <d2d1_1.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace NativeDock {

// Captures the pixels behind the dock (excluding the dock itself, which the window excludes
// from capture) and exposes a Gaussian-blurred version — the "frosted glass" backdrop.
class Backdrop {
public:
    bool Initialize(ID2D1DeviceContext* dc, IWICImagingFactory* wic);
    void OnDeviceLost();            // drop cached GPU resources (bitmaps are device-bound)
    void SetSigma(float sigmaDips);

    // Captures `rect` (screen coordinates). Returns false when capture is unavailable.
    bool Capture(const RECT& rect, float dpi);
    bool HasImage() const { return m_bitmap != nullptr; }
    ID2D1Image* BlurredImage() { return m_output.Get(); }
    const RECT& CapturedRect() const { return m_rect; }
    float Sigma() const { return m_sigma; }

private:
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> m_dc;
    Microsoft::WRL::ComPtr<IWICImagingFactory> m_wic;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_bitmap;
    Microsoft::WRL::ComPtr<ID2D1Effect> m_blur;
    Microsoft::WRL::ComPtr<ID2D1Image> m_output;
    RECT m_rect{};
    float m_sigma = 18.0f;
};

} // namespace NativeDock
