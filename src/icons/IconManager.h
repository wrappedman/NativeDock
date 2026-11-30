#pragma once

#include <windows.h>
#include <d2d1.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <string>
#include <unordered_map>

namespace NativeDock {

class IconManager {
public:
    IconManager();
    ~IconManager();

    IconManager(const IconManager&) = delete;
    IconManager& operator=(const IconManager&) = delete;

    bool Initialize();
    ID2D1Bitmap* GetIconBitmap(ID2D1RenderTarget* rt, const std::wstring& path);
    void ClearCache();

private:
    HICON ExtractBestIcon(const std::wstring& path);
    Microsoft::WRL::ComPtr<ID2D1Bitmap> ConvertHIconToBitmap(ID2D1RenderTarget* rt, HICON hIcon);

    Microsoft::WRL::ComPtr<IWICImagingFactory> m_wicFactory;
    std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap>> m_cache;
};

} // namespace NativeDock
