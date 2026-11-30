#include "common/WinCompat.h"
#include "icons/IconManager.h"
#include "shortcut/ShortcutManager.h"
#include "util/StringUtils.h"
#include "util/Logger.h"

#include <shellapi.h>
#include <shlobj.h>
#include <commoncontrols.h>
#include <algorithm>

// MinGW-w64 declares IID_IImageList (commoncontrols.h) but does not ship it in libuuid,
// so provide the definition here. MSVC gets it from uuid.lib.
#if defined(__MINGW32__) || defined(__MINGW64__)
EXTERN_C const GUID IID_IImageList = { 0x46eb5926, 0x582e, 0x4017, { 0x9f, 0xdf, 0xe8, 0x99, 0x8d, 0xaa, 0x09, 0x50 } };
#endif

namespace NativeDock {

using Microsoft::WRL::ComPtr;

namespace {

bool IsImageFile(const std::wstring& path) {
    std::wstring ext = GetExtension(path);
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" || ext == L".gif" || ext == L".tif" || ext == L".tiff";
}

std::wstring MakeKey(const IconSource& src, UINT size) {
    return src.key + L"@" + std::to_wstring(size);
}

} // namespace

bool IconManager::Initialize() {
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(m_wic.GetAddressOf()));
    ND_LOGHR("WIC factory", hr);
    return SUCCEEDED(hr);
}

void IconManager::ClearCache() {
    m_cache.clear();
}

IImageList* IconManager::JumboList() {
    if (m_jumbo) return m_jumbo.Get();
    if (m_jumboTried) return nullptr;
    m_jumboTried = true;
    HRESULT hr = SHGetImageList(SHIL_JUMBO, IID_IImageList, reinterpret_cast<void**>(m_jumbo.GetAddressOf()));
    if (FAILED(hr)) {
        ND_LOGHR("SHGetImageList(SHIL_JUMBO)", hr);
        m_jumbo.Reset();
        return nullptr;
    }
    return m_jumbo.Get();
}

// ---------------------------------------------------------------------------
// Source construction
// ---------------------------------------------------------------------------
IconSource IconManager::SourceForFile(const std::wstring& path, int index) {
    IconSource src;
    src.kind = IconSource::Kind::File;
    src.path = path;
    src.index = index;
    src.key = L"file:" + ToLower(NormalizePath(path)) + L":" + std::to_wstring(index);
    return src;
}

IconSource IconManager::SourceForShellName(const std::wstring& parsingName) {
    IconSource src;
    src.kind = IconSource::Kind::ShellName;
    src.path = parsingName;
    src.key = L"shell:" + ToLower(parsingName);
    return src;
}

IconSource IconManager::SourceForItem(const DockItemConfig& item) {
    if (!item.customIconPath.empty()) {
        return SourceForFile(item.customIconPath, item.iconIndex);
    }
    TargetInfo t = ClassifyTarget(item.targetPath);
    switch (t.kind) {
    case TargetKind::ShellFolder:
        return SourceForShellName(t.data);
    case TargetKind::StoreApp: {
        IconSource src = SourceForShellName(L"shell:AppsFolder\\" + t.data);
        src.key = L"app:" + ToLower(t.data);
        return src;
    }
    case TargetKind::Uri: {
        std::wstring parsing = IconParsingNameForTarget(item.targetPath);
        if (!parsing.empty()) {
            IconSource src = SourceForShellName(parsing);
            src.key = L"uri:" + ToLower(item.targetPath);
            return src;
        }
        return IconSource{};   // renderer draws a vector fallback
    }
    case TargetKind::File:
        return SourceForFile(t.data, 0);
    default:
        return IconSource{};
    }
}

// ---------------------------------------------------------------------------
// Extraction
// ---------------------------------------------------------------------------
HICON IconManager::ExtractIconHandle(const IconSource& src, UINT desiredSize) {
    HICON icon = nullptr;

    if (src.kind == IconSource::Kind::File) {
        // 1. Ask the file directly for the best match at the wanted size (exes with 256px icons
        //    will hand that over; PrivateExtractIcons never upscales).
        UINT id = 0;
        if (PrivateExtractIconsW(src.path.c_str(), static_cast<UINT>(src.index), desiredSize, desiredSize, &icon, &id, 1, LR_LOADFROMFILE) > 0 && icon) {
            return icon;
        }
        icon = nullptr;

        // 2. System image list (jumbo = 256px) via the shell — works for folders, documents,
        //    shortcuts, .msc files and anything else the shell knows about.
        if (IImageList* list = JumboList()) {
            SHFILEINFOW sfi{};
            if (SHGetFileInfoW(src.path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX) && sfi.iIcon >= 0) {
                if (SUCCEEDED(list->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &icon)) && icon) return icon;
            }
            icon = nullptr;
        }

        // 3. Last resort: the shell's "large" (32px) icon.
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(src.path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES) && sfi.hIcon) {
            return sfi.hIcon;
        }
        return nullptr;
    }

    if (src.kind == IconSource::Kind::ShellName) {
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (FAILED(SHParseDisplayName(src.path.c_str(), nullptr, &pidl, 0, nullptr)) || !pidl) {
            return nullptr;
        }
        HICON result = nullptr;
        SHFILEINFOW sfi{};
        if (IImageList* list = JumboList()) {
            if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi), SHGFI_PIDL | SHGFI_SYSICONINDEX) && sfi.iIcon >= 0) {
                list->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &result);
            }
        }
        if (!result) {
            if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi), SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON)) {
                result = sfi.hIcon;
            }
        }
        CoTaskMemFree(pidl);
        return result;
    }

    if (src.kind == IconSource::Kind::StockIcon) {
        SHSTOCKICONINFO sii{};
        sii.cbSize = sizeof(sii);
        if (SUCCEEDED(SHGetStockIconInfo(static_cast<SHSTOCKICONID>(src.stockId), SHGSI_ICON | SHGSI_LARGEICON, &sii))) {
            return sii.hIcon;
        }
        return nullptr;
    }

    return nullptr;
}

ComPtr<ID2D1Bitmap1> IconManager::BitmapFromWicSource(ID2D1DeviceContext* dc, IWICBitmapSource* source,
                                                      UINT pixelSize, float dpi) {
    if (!m_wic || !dc || !source) return {};

    ComPtr<IWICBitmapSource> finalSource;
    finalSource = source;

    // Pre-scale with WIC's high-quality interpolator so Direct2D only has to do a tiny
    // adjustment afterwards (or none at all). This is what kills the "pixelated" look.
    UINT w = 0, h = 0;
    if (SUCCEEDED(source->GetSize(&w, &h)) && w > 0 && h > 0 && (w != pixelSize || h != pixelSize)) {
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(m_wic->CreateBitmapScaler(scaler.GetAddressOf())) &&
            SUCCEEDED(scaler->Initialize(source, pixelSize, pixelSize, WICBitmapInterpolationModeFant))) {
            finalSource = scaler;
        }
    }

    ComPtr<IWICFormatConverter> converter;
    HRESULT hr = m_wic->CreateFormatConverter(converter.GetAddressOf());
    if (FAILED(hr)) return {};
    hr = converter->Initialize(finalSource.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return {};

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi, dpi);
    ComPtr<ID2D1Bitmap1> bitmap;
    hr = dc->CreateBitmapFromWicBitmap(converter.Get(), &props, bitmap.GetAddressOf());
    if (FAILED(hr)) return {};
    return bitmap;
}

ComPtr<ID2D1Bitmap1> IconManager::BitmapFromHIcon(ID2D1DeviceContext* dc, HICON icon, UINT pixelSize, float dpi) {
    if (!m_wic || !dc || !icon) return {};
    ComPtr<IWICBitmap> wicBitmap;
    HRESULT hr = m_wic->CreateBitmapFromHICON(icon, wicBitmap.GetAddressOf());
    if (FAILED(hr)) return {};
    return BitmapFromWicSource(dc, wicBitmap.Get(), pixelSize, dpi);
}

bool IconManager::DecodeImageFile(ID2D1DeviceContext* dc, const std::wstring& path, UINT pixelSize, float dpi,
                                  ComPtr<ID2D1Bitmap1>& out) {
    if (!m_wic || !dc) return false;
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(m_wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()))) {
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return false;
    out = BitmapFromWicSource(dc, frame.Get(), pixelSize, dpi);
    return out != nullptr;
}

ID2D1Bitmap1* IconManager::GetBitmap(ID2D1DeviceContext* dc, const IconSource& src, UINT pixelSize, float dpi) {
    if (!dc || src.kind == IconSource::Kind::None || pixelSize == 0) return nullptr;
    pixelSize = std::clamp<UINT>(pixelSize, 16, 256);

    const std::wstring key = MakeKey(src, pixelSize);
    auto it = m_cache.find(key);
    if (it != m_cache.end()) {
        return it->second.Get();   // may be null (cached failure)
    }

    ComPtr<ID2D1Bitmap1> bitmap;
    if (src.kind == IconSource::Kind::File && IsImageFile(src.path)) {
        DecodeImageFile(dc, src.path, pixelSize, dpi, bitmap);
    } else {
        // Prefer the largest available source and let WIC scale down with high quality.
        HICON icon = ExtractIconHandle(src, std::max<UINT>(pixelSize, 256));
        if (!icon && pixelSize < 256) icon = ExtractIconHandle(src, pixelSize);
        if (icon) {
            bitmap = BitmapFromHIcon(dc, icon, pixelSize, dpi);
            DestroyIcon(icon);
        }
    }

    if (!bitmap) {
        ND_LOGW(L"icon extraction failed for " + src.path);
    }
    m_cache.emplace(key, bitmap);
    return bitmap.Get();
}

} // namespace NativeDock
