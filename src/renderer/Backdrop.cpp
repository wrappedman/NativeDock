#include "renderer/Backdrop.h"
#include "util/Logger.h"

#include <d2d1effects.h>

namespace NativeDock {

using Microsoft::WRL::ComPtr;

bool Backdrop::Initialize(ID2D1DeviceContext* dc, IWICImagingFactory* wic) {
    m_dc = dc;
    m_wic = wic;
    m_bitmap.Reset();
    m_blur.Reset();
    if (!m_dc || !m_wic) return false;
    HRESULT hr = m_dc->CreateEffect(CLSID_D2D1GaussianBlur, m_blur.GetAddressOf());
    if (FAILED(hr)) {
        ND_LOGHR("GaussianBlur effect", hr);
        m_blur.Reset();
        return false;
    }
    m_blur->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, static_cast<DWORD>(D2D1_BORDER_MODE_HARD));
    m_blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, m_sigma);
    m_output.Reset();
    m_blur->GetOutput(m_output.GetAddressOf());
    return m_output != nullptr;
}

void Backdrop::OnDeviceLost() {
    m_bitmap.Reset();
    m_blur.Reset();
    m_output.Reset();
}

void Backdrop::SetSigma(float sigmaDips) {
    m_sigma = sigmaDips;
    if (m_blur) m_blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, m_sigma);
}

bool Backdrop::Capture(const RECT& rect, float dpi) {
    if (!m_dc || !m_wic || !m_blur) return false;
    const int w = rect.right - rect.left;
    const int h = rect.bottom - rect.top;
    if (w <= 0 || h <= 0) return false;

    HDC screen = GetDC(nullptr);
    if (!screen) return false;
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, w, h);
    bool ok = false;
    if (mem && bmp) {
        HGDIOBJ old = SelectObject(mem, bmp);
        ok = BitBlt(mem, 0, 0, w, h, screen, rect.left, rect.top, SRCCOPY | CAPTUREBLT) != FALSE;
        GdiFlush();
        if (ok) {
            ComPtr<IWICBitmap> wicBitmap;
            HRESULT hr = m_wic->CreateBitmapFromHBITMAP(bmp, nullptr, WICBitmapIgnoreAlpha, wicBitmap.GetAddressOf());
            if (SUCCEEDED(hr)) {
                ComPtr<IWICFormatConverter> converter;
                hr = m_wic->CreateFormatConverter(converter.GetAddressOf());
                if (SUCCEEDED(hr)) {
                    hr = converter->Initialize(wicBitmap.Get(), GUID_WICPixelFormat32bppPBGRA,
                                               WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
                }
                if (SUCCEEDED(hr)) {
                    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                        D2D1_BITMAP_OPTIONS_NONE,
                        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
                        dpi, dpi);
                    ComPtr<ID2D1Bitmap1> bitmap;
                    hr = m_dc->CreateBitmapFromWicBitmap(converter.Get(), &props, bitmap.GetAddressOf());
                    if (SUCCEEDED(hr)) {
                        m_bitmap = bitmap;
                        m_blur->SetInput(0, m_bitmap.Get());
                        m_rect = rect;
                        ok = true;
                    } else {
                        ND_LOGHR("CreateBitmapFromWicBitmap(backdrop)", hr);
                        ok = false;
                    }
                }
            } else {
                ND_LOGHR("CreateBitmapFromHBITMAP", hr);
            }
        }
        if (old) SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    if (mem) DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return ok;
}

} // namespace NativeDock
