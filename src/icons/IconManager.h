#pragma once

#include "common/WinCompat.h"
#include "../config/ConfigManager.h"

#include <d2d1_1.h>
#include <wincodec.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <wrl/client.h>
#include <string>
#include <unordered_map>

namespace NativeDock {

// Describes where an icon comes from. `key` uniquely identifies the source for caching.
struct IconSource {
    enum class Kind { None, File, ShellName, StockIcon };
    Kind kind = Kind::None;
    std::wstring key;
    std::wstring path;      // File: file path · ShellName: shell parsing name (e.g. shell:AppsFolder\...)
    int index = 0;          // icon index inside an exe/dll/ico container
    int stockId = 0;        // SHSTOCKICONID
};

// Extracts icons (exe / lnk / ico / images / shell namespace items / UWP apps) and converts
// them into Direct2D bitmaps pre-scaled to the exact pixel size the renderer needs, so
// nothing is ever upscaled from a tiny 32/64px source. Failures are cached too.
class IconManager {
public:
    bool Initialize();
    void ClearCache();
    IWICImagingFactory* Wic() { return m_wic.Get(); }

    // pixelSize: square size in device pixels; dpi: DPI the bitmap should report (window DPI).
    ID2D1Bitmap1* GetBitmap(ID2D1DeviceContext* dc, const IconSource& src, UINT pixelSize, float dpi);

    static IconSource SourceForItem(const DockItemConfig& item);
    static IconSource SourceForFile(const std::wstring& path, int index = 0);
    static IconSource SourceForShellName(const std::wstring& parsingName);

private:
    HICON ExtractIconHandle(const IconSource& src, UINT desiredSize);
    bool DecodeImageFile(ID2D1DeviceContext* dc, const std::wstring& path, UINT pixelSize, float dpi,
                         Microsoft::WRL::ComPtr<ID2D1Bitmap1>& out);
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> BitmapFromHIcon(ID2D1DeviceContext* dc, HICON icon, UINT pixelSize, float dpi);
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> BitmapFromWicSource(ID2D1DeviceContext* dc, IWICBitmapSource* source,
                                                            UINT pixelSize, float dpi);
    IImageList* JumboList();

    Microsoft::WRL::ComPtr<IWICImagingFactory> m_wic;
    Microsoft::WRL::ComPtr<IImageList> m_jumbo;
    std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap1>> m_cache;
    bool m_jumboTried = false;
};

} // namespace NativeDock
