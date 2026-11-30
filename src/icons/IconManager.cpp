#include "IconManager.h"

#include <shellapi.h>

namespace NativeDock {

IconManager::IconManager() = default;

IconManager::~IconManager() {
    ClearCache();
}

bool IconManager::Initialize() {
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(m_wicFactory.GetAddressOf())
    );
    return SUCCEEDED(hr);
}

void IconManager::ClearCache() {
    m_cache.clear();
}

ID2D1Bitmap* IconManager::GetIconBitmap(ID2D1RenderTarget* rt, const std::wstring& path) {
    if (!rt || path.empty()) return nullptr;

    auto it = m_cache.find(path);
    if (it != m_cache.end()) {
        return it->second.Get();
    }

    // Check if path is a PNG/JPG/BMP image
    auto hasExt = [&](const wchar_t* ext) {
        size_t elen = wcslen(ext);
        return path.size() >= elen && _wcsicmp(path.c_str() + path.size() - elen, ext) == 0;
    };

    if (m_wicFactory && (hasExt(L".png") || hasExt(L".jpg") || hasExt(L".jpeg") || hasExt(L".bmp"))) {
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
        if (SUCCEEDED(m_wicFactory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()))) {
            Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
            if (SUCCEEDED(decoder->GetFrame(0, frame.GetAddressOf()))) {
                Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
                if (SUCCEEDED(m_wicFactory->CreateFormatConverter(converter.GetAddressOf())) &&
                    SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0f, WICBitmapPaletteTypeCustom))) {
                    Microsoft::WRL::ComPtr<ID2D1Bitmap> d2dBmp;
                    if (SUCCEEDED(rt->CreateBitmapFromWicBitmap(converter.Get(), nullptr, d2dBmp.GetAddressOf()))) {
                        ID2D1Bitmap* raw = d2dBmp.Get();
                        m_cache.emplace(path, std::move(d2dBmp));
                        return raw;
                    }
                }
            }
        }
    }

    HICON hIcon = ExtractBestIcon(path);
    if (!hIcon) {
        return nullptr;
    }

    auto bmp = ConvertHIconToBitmap(rt, hIcon);
    DestroyIcon(hIcon);

    if (!bmp) {
        return nullptr;
    }

    ID2D1Bitmap* raw = bmp.Get();
    m_cache.emplace(path, std::move(bmp));
    return raw;
}

HICON IconManager::ExtractBestIcon(const std::wstring& path) {
    if (path.rfind(L"ms-settings:", 0) == 0) {
        // Fallback to shell32 settings-like icon
        HICON hIcon = nullptr;
        ExtractIconExW(L"C:\\Windows\\System32\\shell32.dll", 316, &hIcon, nullptr, 1);
        return hIcon;
    }

    HICON hIcon = nullptr;
    UINT iconId = 0;
    if (PrivateExtractIconsW(path.c_str(), 0, 64, 64, &hIcon, &iconId, 1, LR_LOADFROMFILE) > 0 && hIcon) {
        return hIcon;
    }

    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON)) {
        return sfi.hIcon;
    }

    return nullptr;
}

Microsoft::WRL::ComPtr<ID2D1Bitmap> IconManager::ConvertHIconToBitmap(ID2D1RenderTarget* rt, HICON hIcon) {
    if (!m_wicFactory || !rt || !hIcon) return nullptr;

    Microsoft::WRL::ComPtr<IWICBitmap> wicBitmap;
    HRESULT hr = m_wicFactory->CreateBitmapFromHICON(hIcon, wicBitmap.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    hr = m_wicFactory->CreateFormatConverter(converter.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    hr = converter->Initialize(
        wicBitmap.Get(),
        GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0f,
        WICBitmapPaletteTypeCustom
    );
    if (FAILED(hr)) return nullptr;

    Microsoft::WRL::ComPtr<ID2D1Bitmap> d2dBitmap;
    hr = rt->CreateBitmapFromWicBitmap(converter.Get(), nullptr, d2dBitmap.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    return d2dBitmap;
}

} // namespace NativeDock
