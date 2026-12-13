#include "common/WinCompat.h"
#include "renderer/DockRenderer.h"
#include "renderer/DockLength.h"
#include "process/ProcessMonitor.h"
#include "shortcut/ShortcutManager.h"
#include "util/StringUtils.h"
#include "util/Logger.h"

#include <d2d1effects.h>
#include <dcomp.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace NativeDock {

using Microsoft::WRL::ComPtr;

namespace {
    constexpr float kPad = 10.0f;            // space between icons and the pill edge (DIPs)
    constexpr float kSepW = 10.0f;           // separator slot length
    constexpr float kShadow = 16.0f;         // transparent margin around the pill (shadow / overflow)
    constexpr float kTooltipFontSize = 12.0f;
    constexpr float kTooltipPadX = 10.0f;
    constexpr float kTooltipPadY = 4.0f;
    constexpr float kTooltipGap = 6.0f;
    constexpr float kTooltipCrossReserve = 200.0f;   // bubble width beside a left/right dock
    constexpr float kShadowSigma = 6.0f;
    constexpr float kShadowOffset = 3.0f;    // the pill's shadow falls away from the screen edge
    constexpr float kDragScale = 1.08f;
    constexpr float kHoverHysteresis = 1.5f;   // DIPs the pointer must gain before the icon changes

    inline float Dip(float px, UINT dpi) { return px * 96.0f / static_cast<float>(dpi); }
    inline int   Px(float dip, UINT dpi) { return static_cast<int>(std::lround(dip * static_cast<float>(dpi) / 96.0f)); }
}

// ---------------------------------------------------------------------------
// Lifetime / device
// ---------------------------------------------------------------------------
DockRenderer::DockRenderer(ConfigManager& config, IconManager& icons, AnimationEngine& anim)
    : m_config(config), m_icons(icons), m_anim(anim) {
}

DockRenderer::~DockRenderer() {
    DiscardDeviceResources();
}

bool DockRenderer::Initialize(HWND hwnd) {
    m_hwnd = hwnd;
    m_dpi = GetDpiForWindow(hwnd);
    if (m_dpi == 0) m_dpi = 96;

    if (!m_factory) {
        HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), nullptr,
                                       reinterpret_cast<void**>(m_factory.GetAddressOf()));
        if (FAILED(hr)) return Fail(L"D2D1CreateFactory(ID2D1Factory1)", hr);
    }
    if (!m_dwrite) {
        HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                         reinterpret_cast<IUnknown**>(m_dwrite.GetAddressOf()));
        if (FAILED(hr)) return Fail(L"DWriteCreateFactory", hr);
    }
    return true;
}

void DockRenderer::NotifyDpiChanged() {
    UINT dpi = GetDpiForWindow(m_hwnd);
    if (dpi == 0) dpi = 96;
    if (dpi == m_dpi) return;
    m_dpi = dpi;
    if (m_dc) m_dc->SetDpi(static_cast<float>(m_dpi), static_cast<float>(m_dpi));
    m_icons.ClearCache();      // bitmaps carry the DPI they were created for
    m_shadowDirty = true;
}

bool DockRenderer::Fail(const wchar_t* what, HRESULT hr) {
    if (m_lastError.empty()) {
        m_lastError = std::wstring(what) + L" failed: 0x" + Format(L"%08lX", static_cast<unsigned long>(hr));
    }
    ND_LOGHR(WideToUtf8(what).c_str(), hr);
    return false;
}

bool DockRenderer::CreateDeviceResources() {
    if (m_dc && m_target) return true;
    if (!m_hwnd || !m_factory) return Fail(L"Device initialisation (no window / factory)", E_UNEXPECTED);

    HRESULT hr;
    if (!m_d3d) {
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                               D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                               m_d3d.GetAddressOf(), &level, nullptr);
        const bool warp = FAILED(hr);
        if (warp) {
            ND_LOGW(Format(L"D3D11CreateDevice(hardware) failed 0x%08lX - falling back to WARP (software rasteriser)",
                           static_cast<unsigned long>(hr)));
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                   m_d3d.GetAddressOf(), &level, nullptr);
        }
        if (FAILED(hr)) return Fail(L"D3D11CreateDevice", hr);
        ND_LOGI(Format(L"D3D11 device created (%ls), feature level 0x%04X", warp ? L"WARP software" : L"hardware GPU",
                       static_cast<unsigned>(level)));
    }

    if (!m_d2dDevice) {
        ComPtr<IDXGIDevice> dxgiDevice;
        if (FAILED(m_d3d.As(&dxgiDevice))) return Fail(L"QueryInterface(IDXGIDevice)", E_NOINTERFACE);
        hr = m_factory->CreateDevice(dxgiDevice.Get(), m_d2dDevice.GetAddressOf());
        if (FAILED(hr)) return Fail(L"ID2D1Factory1::CreateDevice", hr);
    }

    if (!m_dc) {
        hr = m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, m_dc.GetAddressOf());
        if (FAILED(hr)) return Fail(L"ID2D1Device::CreateDeviceContext", hr);
        m_dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        m_dc->SetDpi(static_cast<float>(m_dpi), static_cast<float>(m_dpi));
        m_brushesDirty = true;
        m_shadowDirty = true;
    }

    if (!m_swapChain && m_presentation != Presentation::Layered) {   // the layered path has no swap chain
        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        if (FAILED(m_d3d.As(&dxgiDevice))) return Fail(L"QueryInterface(IDXGIDevice) for the swap chain", E_NOINTERFACE);
        HRESULT hr = dxgiDevice->GetAdapter(adapter.GetAddressOf());
        if (FAILED(hr)) return Fail(L"IDXGIDevice::GetAdapter", hr);
        hr = adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(factory.GetAddressOf()));
        if (FAILED(hr)) return Fail(L"IDXGIAdapter::GetParent(IDXGIFactory2)", hr);
        if (m_adapterName.empty()) {
            DXGI_ADAPTER_DESC ad{};
            if (SUCCEEDED(adapter->GetDesc(&ad))) {
                m_adapterName = ad.Description;
                ND_LOGI(Format(L"adapter: %ls (vendor 0x%04X device 0x%04X), dedicated video memory %u MB",
                               ad.Description, static_cast<unsigned>(ad.VendorId), static_cast<unsigned>(ad.DeviceId),
                               static_cast<unsigned>(ad.DedicatedVideoMemory / (1024u * 1024u))));
            }
        }
        if (!CreateSwapChainWithFallback(factory.Get())) return false;
    }

    if (m_presentation == Presentation::Layered) return CreateLayeredTarget();
    return CreateTargetBitmap();
}

// ---------------------------------------------------------------------------
// Layered presentation: D2D renders into a texture, which is copied into a 32-bit DIB and
// handed to UpdateLayeredWindow. Per-pixel alpha comes from DWM's layered-window path.
// ---------------------------------------------------------------------------
bool DockRenderer::CreateLayeredTarget() {
    m_dc->SetTarget(nullptr);
    m_target.Reset();
    m_layerTexture.Reset();
    m_layerStaging.Reset();
    if (m_width == 0 || m_height == 0) return false;
    if (!m_d3dCtx) {
        m_d3d->GetImmediateContext(m_d3dCtx.GetAddressOf());
        if (!m_d3dCtx) return Fail(L"ID3D11Device::GetImmediateContext", E_NOINTERFACE);
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = m_width;
    td.Height = m_height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    HRESULT hr = m_d3d->CreateTexture2D(&td, nullptr, m_layerTexture.GetAddressOf());
    if (FAILED(hr)) return Fail(L"ID3D11Device::CreateTexture2D (layered render texture)", hr);

    ComPtr<IDXGISurface> surface;
    if (FAILED(m_layerTexture.As(&surface))) return Fail(L"QueryInterface(IDXGISurface) on the layered texture", E_NOINTERFACE);
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), m_dpi, m_dpi);
    hr = m_dc->CreateBitmapFromDxgiSurface(surface.Get(), &props, m_target.GetAddressOf());
    if (FAILED(hr)) return Fail(L"ID2D1DeviceContext::CreateBitmapFromDxgiSurface (layered)", hr);
    m_dc->SetTarget(m_target.Get());

    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = m_d3d->CreateTexture2D(&sd, nullptr, m_layerStaging.GetAddressOf());
    if (FAILED(hr)) return Fail(L"ID3D11Device::CreateTexture2D (layered read-back)", hr);

    if (!CreateLayeredDib()) return false;
    if (m_targetLogs++ < 2) {
        ND_LOGI(Format(L"layered target ready: %ux%u px (D2D texture -> read-back -> UpdateLayeredWindow), dpi %u", m_width, m_height, m_dpi));
    }
    return true;
}

bool DockRenderer::CreateLayeredDib() {
    if (!m_memDc) m_memDc = CreateCompatibleDC(nullptr);
    if (!m_memDc) { m_lastError = L"CreateCompatibleDC failed"; ND_LOGE(m_lastError); return false; }
    if (m_dib) {
        SelectObject(m_memDc, m_dibOld);
        DeleteObject(m_dib);
        m_dib = nullptr;
        m_dibOld = nullptr;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = static_cast<LONG>(m_width);
    bi.bmiHeader.biHeight = -static_cast<LONG>(m_height);   // top-down, same row order as the texture
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    m_dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!m_dib || !bits) {
        m_lastError = L"CreateDIBSection failed, error " + std::to_wstring(GetLastError());
        ND_LOGE(m_lastError);
        return false;
    }
    m_dibBits = static_cast<unsigned char*>(bits);
    m_dibOld = SelectObject(m_memDc, m_dib);
    std::memset(m_dibBits, 0, static_cast<size_t>(m_width) * m_height * 4);   // start fully transparent
    return true;
}

bool DockRenderer::PresentLayered() {
    if (!m_d3dCtx || !m_layerTexture || !m_layerStaging || !m_memDc || !m_dib) return false;
    m_d3dCtx->CopyResource(m_layerStaging.Get(), m_layerTexture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT hr = m_d3dCtx->Map(m_layerStaging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) return Fail(L"ID3D11DeviceContext::Map (layered read-back)", hr);
    const size_t rowBytes = static_cast<size_t>(m_width) * 4;
    for (UINT y = 0; y < m_height; ++y) {
        std::memcpy(m_dibBits + static_cast<size_t>(y) * rowBytes,
                    static_cast<const unsigned char*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch, rowBytes);
    }
    m_d3dCtx->Unmap(m_layerStaging.Get(), 0);
    for (const RECT& rect : m_clockRectsPx) DrawClockGdi(rect); // DirectWrite glyphs cannot be trusted on this path
    DrawTooltipGdi();

    SIZE size{ static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
    POINT src{ 0, 0 };
    BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };   // premultiplied source alpha
    if (!UpdateLayeredWindow(m_hwnd, m_memDc, nullptr, &size, m_memDc, &src, 0, &blend, ULW_ALPHA)) {
        m_lastError = L"UpdateLayeredWindow failed, error " + std::to_wstring(GetLastError());
        ND_LOGE(m_lastError);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Swap chain: per-pixel alpha with fallbacks
// ---------------------------------------------------------------------------
namespace {
    // dcomp.dll is loaded lazily: no import library is needed (works with any MinGW-w64).
    using DCompositionCreateDeviceFn = HRESULT (WINAPI*)(IDXGIDevice*, REFIID, void**);
    DCompositionCreateDeviceFn GetDCompositionCreateDevice() {
        const FARPROC proc = GetProcAddress(GetModuleHandleW(L"dcomp.dll"), "DCompositionCreateDevice");
        return proc ? reinterpret_cast<DCompositionCreateDeviceFn>(reinterpret_cast<void*>(proc)) : nullptr;
    }
}

const wchar_t* DockRenderer::SwapChainModeName(SwapChainMode mode) {
    switch (mode) {
    case SwapChainMode::HwndSequential: return L"hwnd-flip-sequential";
    case SwapChainMode::HwndDiscard:    return L"hwnd-flip-discard";
    case SwapChainMode::Composition:    return L"directcomposition";
    case SwapChainMode::Layered:        return L"layered (UpdateLayeredWindow)";
    case SwapChainMode::Opaque:         return L"opaque";
    default:                            return L"auto";
    }
}

bool DockRenderer::ParseSwapChainMode(const wchar_t* name, SwapChainMode& out) {
    if (!name || !*name || wcscmp(name, L"auto") == 0) { out = SwapChainMode::Auto; return true; }
    if (wcscmp(name, L"hwnd") == 0 || wcscmp(name, L"sequential") == 0) { out = SwapChainMode::HwndSequential; return true; }
    if (wcscmp(name, L"discard") == 0)  { out = SwapChainMode::HwndDiscard; return true; }
    if (wcscmp(name, L"dcomp") == 0 || wcscmp(name, L"composition") == 0) { out = SwapChainMode::Composition; return true; }
    if (wcscmp(name, L"layered") == 0)  { out = SwapChainMode::Layered; return true; }
    if (wcscmp(name, L"opaque") == 0)   { out = SwapChainMode::Opaque; return true; }
    return false;
}

// Ask the driver, on a throw-away window with the dock window's styles, whether it accepts a
// premultiplied-alpha flip-model swap chain. Some old Intel drivers answer DXGI_ERROR_INVALID_CALL.
bool DockRenderer::ProbeHwndAlphaSwapChain(std::wstring& detail) {
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    constexpr wchar_t* kProbeClass = L"NativeDockProbeWindowClass";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = inst;
    wc.lpszClassName = kProbeClass;
    RegisterClassExW(&wc);   // ERROR_CLASS_ALREADY_EXISTS is fine
    HWND probe = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kProbeClass, L"",
                                 WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, inst, nullptr);
    if (!probe) {
        detail = L"probe window could not be created (error " + std::to_wstring(GetLastError()) + L") - assuming yes";
        return true;
    }
    bool ok = true;
    ComPtr<ID3D11Device> device;
    ComPtr<IDXGISwapChain1> sc;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   nullptr, 0, D3D11_SDK_VERSION, device.GetAddressOf(), &level, nullptr);
    if (FAILED(hr)) {
        detail = Format(L"no hardware D3D11 device (0x%08lX) - WARP will be used, assuming yes", static_cast<unsigned long>(hr));
    } else {
        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        hr = device.As(&dxgiDevice);
        if (SUCCEEDED(hr)) hr = dxgiDevice->GetAdapter(adapter.GetAddressOf());
        if (SUCCEEDED(hr)) hr = adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(factory.GetAddressOf()));
        if (FAILED(hr)) {
            detail = L"probe could not reach the DXGI factory - assuming yes";
        } else {
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = 16; desc.Height = 16;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            desc.Scaling = DXGI_SCALING_NONE;
            hr = factory->CreateSwapChainForHwnd(device.Get(), probe, &desc, nullptr, nullptr, sc.GetAddressOf());
            ok = SUCCEEDED(hr);
            detail = Format(L"CreateSwapChainForHwnd(premultiplied) on a probe window: 0x%08lX -> %ls",
                            static_cast<unsigned long>(hr), ok ? L"supported" : L"NOT supported (driver rejects per-pixel alpha swap chains)");
        }
    }
    sc.Reset();
    device.Reset();
    DestroyWindow(probe);
    return ok;
}

DockRenderer::Presentation DockRenderer::DecidePresentation(SwapChainMode preferred, bool composed, bool safeMode, std::wstring* detail) {
    if (!composed || safeMode) return Presentation::SwapChain;            // opaque swap chain
    if (preferred == SwapChainMode::Layered) {
        if (detail) *detail = L"forced by --render=layered";
        return Presentation::Layered;
    }
    if (preferred != SwapChainMode::Auto) return Presentation::SwapChain;   // forced hwnd/discard/dcomp/opaque
    std::wstring d;
    const bool ok = ProbeHwndAlphaSwapChain(d);
    if (detail) *detail = d;
    return ok ? Presentation::SwapChain : Presentation::Layered;
}

bool DockRenderer::CreateSwapChainWithFallback(IDXGIFactory2* factory) {
    using M = SwapChainMode;
    std::vector<M> order;
    const auto push = [&](M m) { if (std::find(order.begin(), order.end(), m) == order.end()) order.push_back(m); };

    if (!m_transparent) {
        order.push_back(M::Opaque);                 // DWM composition off / --safe
    } else {
        push(m_activeMode);                         // what worked before a device loss
        if (m_preferredMode != M::Auto) {
            push(m_preferredMode);                  // --render=<mode>
            push(M::Opaque);
        } else {
            push(M::HwndSequential);                // per-pixel alpha straight to the window
            push(M::HwndDiscard);                   //   (Windows 10+ flip-discard variant)
            push(M::Composition);                   // DirectComposition visual (XAML/Chromium path)
            push(M::Opaque);                        // last resort: visible, but no transparency
        }
    }
    for (M mode : order) {
        if (mode == M::Auto || mode == M::Layered) continue;   // layered never uses a swap chain
        if (mode == M::Opaque) m_transparent = false;   // target bitmap / clear colour follow
        if (TrySwapChain(factory, mode)) {
            m_activeMode = mode;
            if (mode == M::Opaque && m_compositionRequested) {
                ND_LOGW(L"per-pixel alpha is not available on this GPU/driver - the dock is drawn on an opaque background");
            }
            return true;
        }
    }
    return Fail(L"creating a swap chain (all modes failed, see above)", E_FAIL);
}

bool DockRenderer::TrySwapChain(IDXGIFactory2* factory, SwapChainMode mode) {
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = std::max<UINT>(1, m_width);
    desc.Height = std::max<UINT>(1, m_height);
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    desc.Scaling = DXGI_SCALING_NONE;
    bool composition = false;
    switch (mode) {
    case SwapChainMode::HwndSequential: break;
    case SwapChainMode::HwndDiscard:
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.Scaling = DXGI_SCALING_STRETCH;
        break;
    case SwapChainMode::Composition:
        composition = true;
        break;
    case SwapChainMode::Opaque:
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        break;
    default: return false;
    }

    m_swapChain.Reset();
    ReleaseComposition();
    const HRESULT hr = composition
        ? factory->CreateSwapChainForComposition(m_d3d.Get(), &desc, nullptr, m_swapChain.GetAddressOf())
        : factory->CreateSwapChainForHwnd(m_d3d.Get(), m_hwnd, &desc, nullptr, nullptr, m_swapChain.GetAddressOf());
    if (FAILED(hr)) {
        m_swapChain.Reset();
        ND_LOGW(Format(L"swap chain %ls failed (0x%08lX): %ux%u %ls effect=%d scaling=%d alpha=%d, hwnd exStyle=0x%08lX",
                       SwapChainModeName(mode), static_cast<unsigned long>(hr), desc.Width, desc.Height,
                       composition ? L"CreateSwapChainForComposition" : L"CreateSwapChainForHwnd",
                       static_cast<int>(desc.SwapEffect), static_cast<int>(desc.Scaling), static_cast<int>(desc.AlphaMode),
                       static_cast<unsigned long>(GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE))));
        return false;
    }
    if (composition) {
        if (!AttachCompositionVisual()) { m_swapChain.Reset(); return false; }
    } else {
        factory->MakeWindowAssociation(m_hwnd, DXGI_MWA_NO_ALT_ENTER);
    }
    DXGI_SWAP_CHAIN_DESC1 act{};
    if (SUCCEEDED(m_swapChain->GetDesc1(&act))) {
        ND_LOGI(Format(L"swap chain created (%ls): %ux%u format=%d alphaMode=%d swapEffect=%d scaling=%d buffers=%u",
                       SwapChainModeName(mode), act.Width, act.Height, static_cast<int>(act.Format), static_cast<int>(act.AlphaMode),
                       static_cast<int>(act.SwapEffect), static_cast<int>(act.Scaling), act.BufferCount));
    } else {
        ND_LOGI(Format(L"swap chain created (%ls), %ux%u", SwapChainModeName(mode), desc.Width, desc.Height));
    }
    return true;
}

bool DockRenderer::AttachCompositionVisual() {
    const DCompositionCreateDeviceFn create = GetDCompositionCreateDevice();
    if (!create) {
        ND_LOGW(L"dcomp.dll!DCompositionCreateDevice is not available");
        return false;
    }
    ComPtr<IDXGIDevice> dxgiDevice;
    HRESULT hr = m_d3d.As(&dxgiDevice);
    if (FAILED(hr)) { ND_LOGHR("QueryInterface(IDXGIDevice) for DirectComposition", hr); return false; }
    ReleaseComposition();
    hr = create(dxgiDevice.Get(), __uuidof(IDCompositionDevice), reinterpret_cast<void**>(&m_dcomp));
    if (FAILED(hr) || !m_dcomp) { ND_LOGHR("DCompositionCreateDevice", hr); return false; }
    hr = m_dcomp->CreateTargetForHwnd(m_hwnd, TRUE, &m_dcompTarget);
    if (FAILED(hr)) { ND_LOGHR("IDCompositionDevice::CreateTargetForHwnd", hr); ReleaseComposition(); return false; }
    hr = m_dcomp->CreateVisual(&m_dcompVisual);
    if (FAILED(hr)) { ND_LOGHR("IDCompositionDevice::CreateVisual", hr); ReleaseComposition(); return false; }
    hr = m_dcompVisual->SetContent(m_swapChain.Get());
    if (FAILED(hr)) { ND_LOGHR("IDCompositionVisual::SetContent", hr); ReleaseComposition(); return false; }
    hr = m_dcompTarget->SetRoot(m_dcompVisual);
    if (FAILED(hr)) { ND_LOGHR("IDCompositionTarget::SetRoot", hr); ReleaseComposition(); return false; }
    hr = m_dcomp->Commit();
    if (FAILED(hr)) { ND_LOGHR("IDCompositionDevice::Commit", hr); ReleaseComposition(); return false; }
    ND_LOGI(L"DirectComposition visual attached to the window (per-pixel alpha via DWM)");
    return true;
}

void DockRenderer::ReleaseComposition() {
    if (m_dcompVisual) { m_dcompVisual->Release(); m_dcompVisual = nullptr; }
    if (m_dcompTarget) { m_dcompTarget->Release(); m_dcompTarget = nullptr; }
    if (m_dcomp)       { m_dcomp->Release(); m_dcomp = nullptr; }
}

bool DockRenderer::CreateTargetBitmap() {
    m_target.Reset();
    if (!m_dc || !m_swapChain || m_width == 0 || m_height == 0) {
        if (m_earlyLogs++ < 3) ND_LOGW(Format(L"CreateTargetBitmap skipped: context=%ls swapChain=%ls size=%ux%u",
                                              m_dc ? L"ok" : L"none", m_swapChain ? L"ok" : L"none", m_width, m_height));
        return false;
    }

    ComPtr<IDXGISurface> surface;
    HRESULT hr = m_swapChain->GetBuffer(0, IID_PPV_ARGS(surface.GetAddressOf()));
    if (FAILED(hr)) return Fail(L"IDXGISwapChain::GetBuffer", hr);

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          m_transparent ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE));
    hr = m_dc->CreateBitmapFromDxgiSurface(surface.Get(), &props, m_target.GetAddressOf());
    if (FAILED(hr)) return Fail(L"ID2D1DeviceContext::CreateBitmapFromDxgiSurface", hr);
    m_dc->SetTarget(m_target.Get());
    if (m_targetLogs++ < 2) {
        ND_LOGI(Format(L"render target bitmap ready: %ux%u px, alpha mode %d, dpi %u", m_width, m_height,
                       static_cast<int>(props.pixelFormat.alphaMode), m_dpi));
    }
    return true;
}

void DockRenderer::DiscardDeviceResources() {
    m_brFill.Reset(); m_brText.Reset(); m_brSeparator.Reset(); m_brDot.Reset(); m_brHighlight.Reset();
    m_brClockBox.Reset(); m_brClockBorder.Reset();
    m_brShadow.Reset(); m_brStart.Reset(); m_brTile.Reset(); m_brTipBg.Reset(); m_brTipText.Reset();
    m_brBorder.Reset(); m_brIconShadow.Reset();
    m_shadowBitmap.Reset(); m_shadowRadius = -1;
    m_tipLayout.Reset(); m_letterLayout.Reset();
    m_icons.ClearCache();
    m_target.Reset();
    m_dc.Reset();
    m_swapChain.Reset();
    ReleaseComposition();
    m_layerTexture.Reset();
    m_layerStaging.Reset();
    m_d3dCtx.Reset();
    if (m_dib) { SelectObject(m_memDc, m_dibOld); DeleteObject(m_dib); m_dib = nullptr; m_dibOld = nullptr; m_dibBits = nullptr; }
    if (m_tipFont) { DeleteObject(m_tipFont); m_tipFont = nullptr; }
    if (m_clockTimeFont) { DeleteObject(m_clockTimeFont); m_clockTimeFont = nullptr; }
    if (m_clockDateFont) { DeleteObject(m_clockDateFont); m_clockDateFont = nullptr; }
    m_clockTimePx = m_clockDatePx = 0;
    m_d2dDevice.Reset();
    m_d3d.Reset();
    m_transparent = m_compositionRequested;   // re-evaluate the alpha path on the next device creation
    m_brushesDirty = true;
    m_shadowDirty = true;
}

void DockRenderer::Resize(UINT widthPx, UINT heightPx) {
    if (widthPx == m_width && heightPx == m_height && (m_target || !m_dc)) return;
    m_width = widthPx;
    m_height = heightPx;
    if (!m_dc) return;
    if (m_presentation == Presentation::Layered) {
        m_dc->SetTarget(nullptr);
        m_target.Reset();
        if (m_width == 0 || m_height == 0) return;
        CreateLayeredTarget();
        m_shadowDirty = true;
        return;
    }
    if (!m_swapChain) return;

    m_dc->SetTarget(nullptr);
    m_target.Reset();
    if (m_width == 0 || m_height == 0) return;

    HRESULT hr = m_swapChain->ResizeBuffers(0, m_width, m_height, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        ND_LOGHR("ResizeBuffers", hr);
        DiscardDeviceResources();
        return;
    }
    CreateTargetBitmap();
    m_shadowDirty = true;
}

// ---------------------------------------------------------------------------
// Brushes, text formats, geometry
// ---------------------------------------------------------------------------
void DockRenderer::EnsureBrushes() {
    const auto& s = m_config.Settings();
    // The brushes cache the theme, the blur state and the background opacity, so they have
    // to be rebuilt whenever one of them changes - which now happens live, while the
    // settings window is open (no device reset in between).
    if (!m_brushesDirty && m_brFill && m_brTipBg && m_brTipText &&
        m_brushDark == m_dark && m_brushBlur == m_blurEnabled &&
        std::fabs(m_brushOpacity - s.backgroundOpacity) < 0.001f) {
        return;
    }
    m_brushesDirty = false;
    m_brushDark = m_dark;
    m_brushBlur = m_blurEnabled;
    m_brushOpacity = s.backgroundOpacity;
    ID2D1DeviceContext* dc = m_dc.Get();
    const bool dark = m_dark;

    auto solid = [&](const D2D1_COLOR_F& c) {
        ComPtr<ID2D1SolidColorBrush> b;
        dc->CreateSolidColorBrush(c, b.GetAddressOf());
        return b;
    };

    // The opacity slider is honoured exactly. Without frosted glass the pill is simply more
    // transparent - that is what the user asked for; the icon shadows keep the icons readable.
    const float alpha = std::clamp(s.backgroundOpacity, 0.05f, 1.0f);
    m_brFill = solid(dark ? D2D1::ColorF(0.09f, 0.09f, 0.11f, alpha) : D2D1::ColorF(0.94f, 0.95f, 0.97f, alpha));

    D2D1_GRADIENT_STOP stops[2] = {
        D2D1::GradientStop(0.0f, dark ? D2D1::ColorF(1, 1, 1, 0.22f) : D2D1::ColorF(1, 1, 1, 0.75f)),
        D2D1::GradientStop(1.0f, dark ? D2D1::ColorF(1, 1, 1, 0.04f) : D2D1::ColorF(0, 0, 0, 0.10f)),
    };
    m_brBorder.Reset();
    {
        ComPtr<ID2D1GradientStopCollection> coll;
        if (SUCCEEDED(dc->CreateGradientStopCollection(stops, 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, coll.GetAddressOf()))) {
            dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 1)),
                                          D2D1::BrushProperties(), coll.Get(), m_brBorder.GetAddressOf());
        }
    }

    m_brText       = solid(dark ? D2D1::ColorF(1, 1, 1, 0.96f) : D2D1::ColorF(0.08f, 0.08f, 0.10f, 1.0f));
    m_brSeparator  = solid(dark ? D2D1::ColorF(1, 1, 1, 0.16f) : D2D1::ColorF(0, 0, 0, 0.14f));
    m_brDot        = solid(dark ? D2D1::ColorF(0.80f, 0.80f, 0.82f, 0.95f) : D2D1::ColorF(0.15f, 0.15f, 0.18f, 0.90f));
    m_brHighlight  = solid(dark ? D2D1::ColorF(1, 1, 1, 0.16f) : D2D1::ColorF(0, 0, 0, 0.08f));
    m_brShadow     = solid(D2D1::ColorF(0, 0, 0, dark ? 0.55f : 0.28f));
    m_brStart      = solid(D2D1::ColorF(0.00f, 0.47f, 0.83f, 1.0f));
    m_brTile       = solid(D2D1::ColorF(0.27f, 0.44f, 0.82f, 1.0f));
    m_brTipBg      = solid(dark ? D2D1::ColorF(0.12f, 0.12f, 0.14f, 0.86f) : D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.94f));
    m_brTipText    = solid(dark ? D2D1::ColorF(1, 1, 1, 0.96f) : D2D1::ColorF(0.08f, 0.08f, 0.10f, 1.0f));
    m_brClockBox   = solid(dark ? D2D1::ColorF(1, 1, 1, 0.12f) : D2D1::ColorF(0, 0, 0, 0.07f));
    m_brClockBorder= solid(dark ? D2D1::ColorF(1, 1, 1, 0.20f) : D2D1::ColorF(0, 0, 0, 0.12f));

    D2D1_GRADIENT_STOP shadowStops[2] = {
        D2D1::GradientStop(0.0f, D2D1::ColorF(0, 0, 0, dark ? 0.38f : 0.22f)),
        D2D1::GradientStop(1.0f, D2D1::ColorF(0, 0, 0, 0.0f)),
    };
    m_brIconShadow.Reset();
    {
        ComPtr<ID2D1GradientStopCollection> coll;
        if (SUCCEEDED(dc->CreateGradientStopCollection(shadowStops, 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, coll.GetAddressOf()))) {
            dc->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 0), 1.0f, 1.0f),
                D2D1::BrushProperties(), coll.Get(), m_brIconShadow.GetAddressOf());
        }
    }
}

void DockRenderer::EnsureTextFormats() {
    if (m_tipFormat) return;
    HRESULT hr = m_dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                            DWRITE_FONT_STRETCH_NORMAL, kTooltipFontSize, L"en-US", m_tipFormat.GetAddressOf());
    if (SUCCEEDED(hr)) {
        m_tipFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_tipFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        m_tipFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        // Trimming sign for a name that is wider than the dock can show (see TextLayout).
        m_dwrite->CreateEllipsisTrimmingSign(m_tipFormat.Get(), m_ellipsis.GetAddressOf());
    } else {
        ND_LOGHR("CreateTextFormat(tooltip)", hr);
    }

    // Icon font for the settings gear (present on every Windows 10/11 install).
    const wchar_t* family = L"Segoe MDL2 Assets";
    ComPtr<IDWriteFontCollection> collection;
    if (SUCCEEDED(m_dwrite->GetSystemFontCollection(collection.GetAddressOf())) && collection) {
        UINT32 index = 0; BOOL exists = FALSE;
        if (SUCCEEDED(collection->FindFamilyName(L"Segoe MDL2 Assets", &index, &exists)) && exists) {
            m_hasMdl2 = true;
        } else if (SUCCEEDED(collection->FindFamilyName(L"Segoe Fluent Icons", &index, &exists)) && exists) {
            m_hasMdl2 = true;
            family = L"Segoe Fluent Icons";
        }
    }
    if (m_hasMdl2) {
        hr = m_dwrite->CreateTextFormat(family, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                        DWRITE_FONT_STRETCH_NORMAL, 20.0f, L"en-US", m_glyphFormat.GetAddressOf());
        if (SUCCEEDED(hr)) {
            m_glyphFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            m_glyphFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            m_hasMdl2 = false;
        }
    }
}

void DockRenderer::EnsureShadowBitmap(const D2D1_RECT_F& pill, float radius) {
    // Render and cache the shadow for the fixed background, including any manual length.
    const float bw = m_m.pillInner + 2 * m_m.pad, bh = m_m.pillCross;
    if (m_shadowBitmap && !m_shadowDirty && std::fabs(m_shadowRect.right - m_shadowRect.left - bw) < 0.5f &&
        std::fabs(m_shadowRect.bottom - m_shadowRect.top - bh) < 0.5f && m_shadowRadius == radius) {
        return;
    }
    m_shadowBitmap.Reset();
    m_shadowDirty = false;

    const UINT dpi = m_dpi;
    const UINT pxW = static_cast<UINT>(std::max(1, Px(bw + 2 * kShadow, dpi)));
    const UINT pxH = static_cast<UINT>(std::max(1, Px(bh + 2 * kShadow, dpi)));
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        static_cast<float>(dpi), static_cast<float>(dpi));

    ID2D1DeviceContext* dc = m_dc.Get();
    ComPtr<ID2D1Bitmap1> shape;
    if (FAILED(dc->CreateBitmap(D2D1::SizeU(pxW, pxH), nullptr, 0, props, shape.GetAddressOf()))) return;
    ComPtr<ID2D1Bitmap1> result;
    if (FAILED(dc->CreateBitmap(D2D1::SizeU(pxW, pxH), nullptr, 0, props, result.GetAddressOf()))) return;

    const D2D1_RECT_F r = D2D1::RectF(kShadow, kShadow, kShadow + bw, kShadow + bh);
    // macOS casts the pill's shadow away from the screen edge (downwards on a bottom dock,
    // towards the desktop on a left/right dock), not straight down from its centre.
    const float dx = m_m.vertical ? (m_m.growSign > 0 ? kShadowOffset : -kShadowOffset) : 0.0f;
    const float dy = m_m.vertical ? 0.0f : kShadowOffset;
    const D2D1_RECT_F rs = D2D1::RectF(r.left + dx, r.top + dy, r.right + dx, r.bottom + dy);
    dc->SetTarget(shape.Get());
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    dc->FillRoundedRectangle(D2D1::RoundedRect(rs, radius, radius), m_brShadow.Get());
    if (dc->EndDraw() != S_OK) { dc->SetTarget(m_target.Get()); return; }

    ComPtr<ID2D1Effect> blur;
    if (FAILED(dc->CreateEffect(CLSID_D2D1GaussianBlur, blur.GetAddressOf()))) { dc->SetTarget(m_target.Get()); return; }
    blur->SetInput(0, shape.Get());
    blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, kShadowSigma);
    blur->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, static_cast<DWORD>(D2D1_BORDER_MODE_HARD));

    dc->SetTarget(result.Get());
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    ComPtr<ID2D1Image> blurred;
    blur->GetOutput(blurred.GetAddressOf());
    dc->DrawImage(blurred.Get(), D2D1::Point2F(0, 0));
    dc->EndDraw();
    dc->SetTarget(m_target.Get());

    m_shadowBitmap = result;
    m_shadowRect = D2D1::RectF(0, 0, bw, bh);
    m_shadowRadius = radius;
}

IDWriteTextLayout* DockRenderer::TextLayout(const std::wstring& text, IDWriteTextFormat* format, float maxWidth,
                                            ComPtr<IDWriteTextLayout>& cache, std::wstring& key) {
    // The cache is keyed by the text *and* its width: the tooltip is measured against the
    // window, which follows the dock's length.
    const std::wstring k = text + L"@" + std::to_wstring(static_cast<long long>(std::lround(maxWidth)));
    if (cache && key == k) return cache.Get();
    cache.Reset();
    if (!format || text.empty()) { key.clear(); return nullptr; }
    HRESULT hr = m_dwrite->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format, maxWidth, 2000.0f,
                                            cache.GetAddressOf());
    if (FAILED(hr)) { key.clear(); return nullptr; }
    // A name that does not fit ends in "…" instead of being cut through a glyph.
    if (m_ellipsis) {
        const DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        cache->SetTrimming(&trimming, m_ellipsis.Get());
    }
    key = k;
    return cache.Get();
}

// ---------------------------------------------------------------------------
// Metrics & layout
// ---------------------------------------------------------------------------
void DockRenderer::ComputeMetrics(UINT dpi, float availableAlongDips) {
    const auto& s = m_config.Settings();
    Metrics m;
    m.dpi = dpi;
    m.vertical = (s.position != DockPosition::Bottom);
    m.right = (s.position == DockPosition::Right);
    m.magnify = s.enableMagnification && s.maxMagnification > 1.0f;
    m.maxMag = m.magnify ? std::clamp(s.maxMagnification, 1.0f, 3.0f) : 1.0f;
    m.range = std::max(0.5f, s.magnifyRange);
    m.iconSize = s.iconSize;
    m.spacing = s.iconSpacing;
    m.pad = kPad;
    m.sepW = kSepW;
    m.sideMargin = kShadow;
    m.bottomMargin = kShadow;
    m.radius = s.cornerRadius;

    const int n = m_model ? m_model->Count() : 0;
    float content = 0.0f;
    for (int i = 0; i < n; ++i) {
        content += (m_model->At(i).kind == DockEntryKind::Separator) ? m.sepW : m.iconSize;
        if (i + 1 < n) content += m.spacing;
    }

    const DockLengthResult length = ComputeDockLength(content, m.pad, s.dockLengthAuto,
                                                       s.dockLength, availableAlongDips);
    const float inner = length.inner;
    m.fit = length.fit;
    m.iconSize *= m.fit;
    m.spacing *= m.fit;
    m.sepW *= m.fit;
    content *= m.fit;

    m.content = content;
    m.pillInner = inner;
    m.maxOverflow = m.iconSize * (m.maxMag - 1.0f);
    m.magnifyExtra = m.magnify ? m.maxOverflow * (2.0f * m.range + 1.0f) : 0.0f;
    m.areaLen = inner + m.magnifyExtra;
    m.baseStart = (m.areaLen - content) * 0.5f;
    m.pillCross = 2 * m.pad + m.iconSize;

    // Apple's dock names the icon on every edge. A left/right dock carries the bubble *beside*
    // the pill, so the window needs that room across the axis (that band stays click-through).
    m.tipReserve = (m.vertical && s.enableTooltips) ? kTooltipCrossReserve : 0.0f;

    if (!m.vertical) {
        m.crossStart = m.maxOverflow + kTooltipFontSize + 2 * kTooltipPadY + kTooltipGap + kShadow;
        m.windowCross = m.crossStart + m.pillCross + m.bottomMargin;
        m.alongLen = 2 * m.sideMargin + m.areaLen;
        m.growSign = -1;
    } else {
        // The reserve sits on the desktop side, so the pill keeps its edge margin.
        m.crossStart = m.sideMargin + (m.right ? (m.maxOverflow + m.tipReserve) : 0.0f);
        m.windowCross = m.sideMargin * 2 + m.pillCross + m.maxOverflow + m.tipReserve;
        m.alongLen = 2 * m.sideMargin + m.areaLen;
        m.growSign = m.right ? -1 : 1;
    }

    m.iconPx = static_cast<UINT>(std::ceil(m.iconSize * std::max(m.maxMag, kDragScale) * dpi / 96.0f));
    m.iconPx = std::clamp<UINT>(m.iconPx, 16, 256);

    // Letter tile font size follows the icon size.
    const float letterSize = std::max(8.0f, m.iconSize * 0.42f);
    if (!m_letterFormat || std::fabs(m_letterFormatSize - letterSize) > 0.01f) {
        m_letterFormat.Reset();
        m_letterLayout.Reset();
        m_letterKey.clear();
        if (SUCCEEDED(m_dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                                DWRITE_FONT_STRETCH_NORMAL, letterSize, L"en-US", m_letterFormat.GetAddressOf()))) {
            m_letterFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            m_letterFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            m_letterFormatSize = letterSize;
        }
    }

    // The cached shadow bitmap is painted in the dock's own axis frame, so the side the pill
    // casts its shadow towards changes with the edge (see EnsureShadowBitmap): moving the dock
    // between the two side edges must rebuild it, and the window size alone does not change.
    if (m.vertical != m_m.vertical || m.right != m_m.right) m_shadowDirty = true;

    m_m = m;
}

void DockRenderer::UpdateMagnifyTargets() {
    const int n = m_model ? m_model->Count() : 0;
    // Magnification follows the *continuous* cursor position relative to the base layout (as on
    // macOS), so crossing the gap between two icons never snaps everything back to 1.0.
    const bool active = m_m.magnify && m_cursorInside && m_dragEntry < 0;
    const float radius = m_m.iconSize * m_m.range;
    for (int i = 0; i < n; ++i) {
        float target = 1.0f;
        if (active && m_layout[i].baseLen > 0.0f && !m_layout[i].sep) {
            const float dist = std::fabs(m_cursorAlong - m_layout[i].baseCenter);
            if (dist < radius) {
                const float t = 1.0f - dist / radius;
                const float smooth = 0.5f * (1.0f - std::cos(t * 3.14159265f));
                target = 1.0f + (m_m.maxMag - 1.0f) * smooth;
            }
        }
        m_anim.SetTargetScale(static_cast<size_t>(i), target);
    }
}

void DockRenderer::UpdateLayout() {
    const int n = m_model ? m_model->Count() : 0;
    if (static_cast<int>(m_layout.size()) != n) m_layout.resize(n);
    m_anim.Resize(static_cast<size_t>(n));
    if (n == 0) return;

    // Base (unscaled) layout: what the dock looks like with the mouse away.
    float base = m_m.baseStart;
    for (int i = 0; i < n; ++i) {
        Layout& L = m_layout[i];
        L.sep = (m_model->At(i).kind == DockEntryKind::Separator);
        L.baseLen = L.sep ? m_m.sepW : m_m.iconSize;
        L.baseAlong = base;
        L.baseCenter = base + L.baseLen * 0.5f;
        base += L.baseLen + m_m.spacing;
    }

    UpdateMagnifyTargets();

    // Current lengths (animated scales) and target positions with the insertion gap.
    // A gap exists while dragging an entry (it follows the cursor) or while files are dragged
    // over the dock from Explorer (then a default-sized slot is reserved for the new item).
    const bool dragging = (m_dragEntry >= 0 && m_dragEntry < n);
    const int drag = dragging ? m_dragEntry : -1;
    int insert = -1;
    if (dragging) {
        insert = (m_insertEntry >= 0 && m_insertEntry <= n) ? m_insertEntry : drag;
    } else if (m_dropEntry < 0 && m_dropInsert >= 0 && m_dropInsert <= n) {
        insert = m_dropInsert;
    }
    const float gapLen = dragging ? m_layout[drag].baseLen : m_m.iconSize;

    for (int i = 0; i < n; ++i) {
        Layout& L = m_layout[i];
        L.scale = (L.sep || i == drag) ? 1.0f : m_anim.Scale(static_cast<size_t>(i));
        L.len = L.baseLen * L.scale;
    }

    float cur = 0.0f;
    bool placed = false;
    float gapAlong = 0.0f;
    for (int i = 0; i < n; ++i) {
        if (i == drag) continue;
        if (insert >= 0 && i == insert) {
            gapAlong = cur;
            cur += gapLen + m_m.spacing;
        }
        m_layout[i].along = cur;
        cur += m_layout[i].len + m_m.spacing;
        placed = true;
    }
    if (insert == n) gapAlong = placed ? (cur - m_m.spacing) : 0.0f;
    if (dragging && (insert == drag)) gapAlong = m_layout[drag].baseAlong;   // no movement yet
    if (dragging && !placed) gapAlong = 0.0f;

    const float total = placed ? (cur - m_m.spacing) : ((insert >= 0) ? gapLen : 0.0f);
    float shift;
    const auto& s = m_config.Settings();
    if (dragging) {
        shift = m_m.baseStart;                                   // the gap replaces the slot: no net growth
    } else if (insert >= 0) {
        shift = (m_m.areaLen - total) * 0.5f;                    // drop preview: keep the group centred
    } else {
        // Magnified or not, the group stays centred: the dock keeps its length and its place
        // and the magnification "wave" travels along it under the pointer, as on macOS.
        // (Anchoring the point under the cursor instead makes the whole pill slide and
        // wobble while the pointer moves, which looks wrong.)
        shift = (m_m.areaLen - total) * 0.5f;
    }

    // Alignment decides which side may grow.
    float end = 0.0f;
    for (int i = 0; i < n; ++i) {
        if (i == drag) continue;
        end = std::max(end, m_layout[i].along + m_layout[i].len);
    }
    const float slackEnd = m_m.areaLen + m_m.sideMargin - end;
    switch (s.alignment) {
    case DockAlignment::Left:
        shift = std::clamp(shift, m_m.baseStart, std::max(m_m.baseStart, slackEnd));
        break;
    case DockAlignment::Right:
        shift = std::clamp(shift, std::min(-m_m.sideMargin, m_m.baseStart), m_m.baseStart);
        break;
    default:
        shift = std::clamp(shift, -m_m.sideMargin, std::max(-m_m.sideMargin, slackEnd));
        break;
    }

    for (int i = 0; i < n; ++i) {
        m_layout[i].along += shift;
        m_anim.SetTargetAlong(static_cast<size_t>(i), m_layout[i].along);
    }
    if (dragging) {
        m_anim.SetTargetAlong(static_cast<size_t>(drag), gapAlong + shift);
    }
}

// ---------------------------------------------------------------------------
// Geometry queries
// ---------------------------------------------------------------------------
D2D1_RECT_F DockRenderer::AlongRect(float alongWin, float len, float crossStart, float crossLen) const {
    if (m_m.vertical) return D2D1::RectF(crossStart, alongWin, crossStart + crossLen, alongWin + len);
    return D2D1::RectF(alongWin, crossStart, alongWin + len, crossStart + crossLen);
}

D2D1_POINT_2F DockRenderer::AlongPoint(float alongWin, float cross) const {
    return m_m.vertical ? D2D1::Point2F(cross, alongWin) : D2D1::Point2F(alongWin, cross);
}

DockPlacementPx DockRenderer::GetDesiredSize(UINT dpi, int availableAlongPx) {
    m_availableAlongDips = Dip(availableAlongPx, dpi);
    ComputeMetrics(dpi, m_availableAlongDips);
    DockPlacementPx p;
    const float alongStart = kShadow + (m_m.areaLen - m_m.pillInner) * 0.5f - m_m.pad;
    const float alongEnd = alongStart + m_m.pillInner + 2 * m_m.pad;
    if (!m_m.vertical) {
        p.width = Px(m_m.alongLen, dpi);
        p.height = Px(m_m.windowCross, dpi);
        p.pillLeft = Px(alongStart, dpi);
        p.pillTop = Px(m_m.crossStart, dpi);
        p.pillRight = p.width - Px(alongEnd, dpi);
        p.pillBottom = p.height - Px(m_m.crossStart + m_m.pillCross, dpi);
    } else {
        p.width = Px(m_m.windowCross, dpi);
        p.height = Px(m_m.alongLen, dpi);
        p.pillLeft = Px(m_m.crossStart, dpi);
        p.pillTop = Px(alongStart, dpi);
        p.pillRight = p.width - Px(m_m.crossStart + m_m.pillCross, dpi);
        p.pillBottom = p.height - Px(alongEnd, dpi);
    }
    return p;
}

float DockRenderer::AlongFromPoint(float xPx, float yPx) {
    return (m_m.vertical ? Dip(yPx, m_dpi) : Dip(xPx, m_dpi)) - kShadow;
}

float DockRenderer::CrossFromPoint(float xPx, float yPx) {
    return m_m.vertical ? Dip(xPx, m_dpi) : Dip(yPx, m_dpi);
}

int DockRenderer::HitTest(float xPx, float yPx) {
    if (!m_model) return -1;
    UpdateLayout();
    const int n = m_model->Count();
    const float along = AlongFromPoint(xPx, yPx);
    const float cross = CrossFromPoint(xPx, yPx);
    const float cs = m_m.crossStart, ce = cs + m_m.pillCross;
    const float lo = (m_m.growSign < 0) ? cs - m_m.maxOverflow : cs;
    const float hi = (m_m.growSign > 0) ? ce + m_m.maxOverflow : ce;
    if (cross < lo || cross > hi) return -1;
    for (int i = 0; i < n; ++i) {
        const float a = m_anim.Along(static_cast<size_t>(i));
        if (along >= a && along <= a + m_layout[i].len) return i;
    }
    return -1;
}

// Which entry counts as hovered. Clicks use HitTest (a gap is a gap), but for the hover
// feedback we snap to the nearest icon: crossing the spacing between two icons must not
// drop the lift / tooltip / magnification for a frame.
int DockRenderer::HoverEntry(float xPx, float yPx) {
    const int hit = HitTest(xPx, yPx);
    if (hit >= 0 || !m_model || m_dragEntry >= 0) return hit;
    const float along = AlongFromPoint(xPx, yPx);
    const float cross = CrossFromPoint(xPx, yPx);
    const float cs = m_m.crossStart, ce = cs + m_m.pillCross;
    const float lo = (m_m.growSign < 0) ? cs - m_m.maxOverflow : cs;
    const float hi = (m_m.growSign > 0) ? ce + m_m.maxOverflow : ce;
    if (cross < lo || cross > hi) return -1;
    if (!IsInsidePill(xPx, yPx)) return -1;
    int best = -1;
    float bestDist = 1e9f;
    const int n = m_model->Count();
    for (int i = 0; i < n; ++i) {
        if (m_layout[i].sep) continue;                    // separators never take the hover
        const float a = m_anim.Along(static_cast<size_t>(i));
        const float d = std::fabs(along - (a + m_layout[i].len * 0.5f));
        if (d < bestDist) { bestDist = d; best = i; }
    }
    // Hysteresis: while the icons still ease towards their magnified positions the pointer can
    // be closest to the neighbour for a frame or two. Keeping the current icon unless the
    // pointer is clearly nearer to another one stops the name bubble from flickering between
    // two labels underneath a mouse that is not moving.
    if (m_model->IsValid(m_hovered) && m_hovered < n && !m_layout[m_hovered].sep) {
        const float a = m_anim.Along(static_cast<size_t>(m_hovered));
        const float d = std::fabs(along - (a + m_layout[m_hovered].len * 0.5f));
        if (d <= bestDist + kHoverHysteresis) return m_hovered;
    }
    return bestDist <= (m_m.iconSize + m_m.spacing) * 0.75f ? best : -1;
}

bool DockRenderer::IsInsidePill(float xPx, float yPx) {
    if (!m_model) return false;
    UpdateLayout();
    const float along = AlongFromPoint(xPx, yPx);
    const float cross = CrossFromPoint(xPx, yPx);
    if (cross < m_m.crossStart || cross > m_m.crossStart + m_m.pillCross) return false;
    // Match the fixed painted background. Magnified icons outside it are hit-tested separately.
    const float start = (m_m.areaLen - m_m.pillInner) * 0.5f - m_m.pad;
    return along >= start && along <= start + m_m.pillInner + 2 * m_m.pad;
}

int DockRenderer::InsertIndexForAlong(float alongDips, int excludeEntry) {
    if (!m_model) return 0;
    UpdateLayout();
    const int n = m_model->Count();
    for (int i = 0; i < n; ++i) {
        if (i == excludeEntry) continue;
        if (alongDips < m_layout[i].baseCenter) return i;
    }
    return n;
}

// ---------------------------------------------------------------------------
// State setters
// ---------------------------------------------------------------------------
void DockRenderer::SetHovered(int entry) {
    m_hovered = entry;
    m_anim.SetHovered(entry);
}

void DockRenderer::SetCursor(float alongDips, bool inside) {
    m_cursorAlong = alongDips;
    m_cursorInside = inside;
}

void DockRenderer::SetDrag(int dragEntry, int insertEntry, float cursorAlong, float cursorCross, bool outside) {
    // A cancelled drag (or a new one) must not leave the old icon lifted.
    if (m_dragEntry >= 0 && m_dragEntry != dragEntry) {
        m_anim.SetTargetLift(static_cast<size_t>(m_dragEntry), 0.0f);
    }
    m_dragEntry = dragEntry;
    m_insertEntry = insertEntry;
    m_dragCursorAlong = cursorAlong;
    m_dragCursorCross = cursorCross;
    m_dragOutside = outside;
    if (dragEntry >= 0) {
        m_anim.SetTargetLift(static_cast<size_t>(dragEntry), 1.0f);
        m_anim.StopBounce(static_cast<size_t>(dragEntry));
    }
}

void DockRenderer::SetDrop(int dropEntry, int insertEntry) {
    m_dropEntry = dropEntry;
    m_dropInsert = insertEntry;
}


// ---------------------------------------------------------------------------
// Entry helpers
// ---------------------------------------------------------------------------
std::wstring DockRenderer::EntryName(int i) const {
    if (!m_model || !m_model->IsValid(i)) return {};
    const DockEntry& e = m_model->At(i);
    switch (e.kind) {
    case DockEntryKind::Item: {
        const auto& items = m_config.Items();
        if (e.itemIndex >= 0 && e.itemIndex < static_cast<int>(items.size())) return items[static_cast<size_t>(e.itemIndex)].name;
        return {};
    }
    case DockEntryKind::Separator:
        return {};
    case DockEntryKind::RunningApp: {
        if (!m_procs || e.appIndex < 0 || e.appIndex >= static_cast<int>(m_procs->Apps().size())) return {};
        return m_procs->Apps()[static_cast<size_t>(e.appIndex)].displayName;
    }
    case DockEntryKind::SettingsButton:
        return L"Settings";
    }
    return {};
}

IconSource DockRenderer::EntryIconSource(int i) const {
    if (!m_model || !m_model->IsValid(i)) return {};
    const DockEntry& e = m_model->At(i);
    if (e.kind == DockEntryKind::Item) {
        const auto& items = m_config.Items();
        if (e.itemIndex >= 0 && e.itemIndex < static_cast<int>(items.size())) return IconManager::SourceForItem(items[static_cast<size_t>(e.itemIndex)]);
    } else if (e.kind == DockEntryKind::RunningApp && m_procs && e.appIndex >= 0 && e.appIndex < static_cast<int>(m_procs->Apps().size())) {
        const std::wstring& path = m_procs->Apps()[static_cast<size_t>(e.appIndex)].exePath;
        if (path.find(L'\\') != std::wstring::npos) return IconManager::SourceForFile(path);
    }
    return {};
}

bool DockRenderer::EntryIsRunning(int i) const {
    if (!m_model || !m_model->IsValid(i)) return false;
    const DockEntry& e = m_model->At(i);
    if (e.kind == DockEntryKind::RunningApp) return true;
    if (e.kind != DockEntryKind::Item) return false;
    return m_model->IsItemRunning(e.itemIndex);
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------
void DockRenderer::Render() {
    if (!m_dc || !m_target) {
        if (GetTickCount64() < m_deviceRetryTick) return;   // last attempt failed: retry once a second
        m_deviceRetryTick = GetTickCount64() + 1000;
        if (!CreateDeviceResources() || !m_dc || !m_target) {
            if (m_earlyLogs++ < 3) ND_LOGW(L"Render() skipped: no device context / target bitmap (see the errors above)");
            return;
        }
        m_earlyLogs = 0;
    }
    if (m_width == 0 || m_height == 0) {
        if (m_earlyLogs++ < 3) ND_LOGW(Format(L"Render() skipped: client size is %ux%u", m_width, m_height));
        return;
    }

    // Use the same monitor limit as placement. The window also includes transparent
    // magnification margins, so its size is not a valid screen-availability limit.
    ComputeMetrics(m_dpi, m_availableAlongDips);
    UpdateLayout();
    EnsureBrushes();
    EnsureTextFormats();

    const int n = m_model ? m_model->Count() : 0;
    const auto& s = m_config.Settings();

    // The background stays fixed at the unscaled layout, independently of the animated icons.
    // Its size and position must not follow the magnification wave or its easing frames.
    const float alongStart = kShadow + (m_m.areaLen - m_m.pillInner) * 0.5f - m_m.pad;
    const float alongEnd = alongStart + m_m.pillInner + 2 * m_m.pad;
    const D2D1_RECT_F pill = AlongRect(alongStart, alongEnd - alongStart, m_m.crossStart, m_m.pillCross);
    const float radius = std::max(0.0f, std::min({ m_m.radius, m_m.pillCross * 0.5f, (alongEnd - alongStart) * 0.5f }));

    POINT origin{ 0, 0 };
    ClientToScreen(m_hwnd, &origin);
    m_origin = origin;
    {
        RECT live{};
        live.left = Px(pill.left, m_dpi);   live.top = Px(pill.top, m_dpi);
        live.right = Px(pill.right, m_dpi); live.bottom = Px(pill.bottom, m_dpi);
        m_livePill = live;
        m_livePillRadiusPx = Px(m_m.radius, m_dpi);
    }

    // The drop shadow is a bitmap rendered into off-screen targets. That must happen *before*
    // BeginDraw: switching targets / nesting BeginDraw inside an active draw block is invalid.
    {
        const float baseStart = alongStart;
        const float baseEnd = alongEnd;
        const D2D1_RECT_F basePill = AlongRect(baseStart, baseEnd - baseStart, m_m.crossStart, m_m.pillCross);
        const float baseRadius = std::max(0.0f, std::min({ m_m.radius, m_m.pillCross * 0.5f, (baseEnd - baseStart) * 0.5f }));
        EnsureShadowBitmap(basePill, baseRadius);
    }

    ID2D1DeviceContext* dc = m_dc.Get();
    dc->BeginDraw();
    dc->Clear(m_transparent ? D2D1::ColorF(0, 0, 0, 0) : D2D1::ColorF(0.16f, 0.17f, 0.20f, 1.0f));
    dc->SetTransform(D2D1::Matrix3x2F::Identity());

    const float hide = m_anim.HideOffset();
    if (hide > 0.0005f) {
        dc->SetTransform(m_m.vertical
            ? D2D1::Matrix3x2F::Translation(m_m.right ? hide * m_width : -hide * m_width, 0)
            : D2D1::Matrix3x2F::Translation(0, hide * m_height));
    }

    DrawPill(dc, pill, radius);

    const float pillStart = m_m.crossStart, pillEnd = pillStart + m_m.pillCross;
    const float anchor = (m_m.growSign > 0) ? pillStart + m_m.pad : pillEnd - m_m.pad;
    // The running dot sits in the middle of the gap between the icon and the pill's edge that
    // faces the screen - the bottom of a bottom dock, the outer side of a left/right dock -
    // exactly as on macOS; the icons grow away from that edge.
    const float dotCross = (m_m.growSign > 0) ? pillStart + m_m.pad * 0.5f : pillEnd - m_m.pad * 0.5f;
    // Across the axis the name bubble goes just past the largest icon the magnification can
    // produce, so it never moves while the pointer travels inside the same icon.
    const float restIconEdge = (m_m.growSign > 0) ? (pillEnd - m_m.pad + m_m.maxOverflow)
                                                  : (pillStart + m_m.pad - m_m.maxOverflow);

    int tooltipEntry = -1;
    float tooltipCenter = 0, tooltipCross = 0;
    m_tipText.clear();                     // only set again when a tooltip is drawn this frame
    m_clockRectsPx.clear();               // record the boxes drawn in this frame

    for (int i = 0; i < n; ++i) {
        if (i == m_dragEntry) continue;
        const Layout& L = m_layout[i];
        const float a = kShadow + m_anim.Along(static_cast<size_t>(i));

        if (L.sep) {
            const float mid = a + L.len * 0.5f;
            if (m_brSeparator) {
                if (m_m.vertical) {
                    dc->DrawLine(D2D1::Point2F(pillStart + m_m.pad, mid), D2D1::Point2F(pillEnd - m_m.pad, mid), m_brSeparator.Get(), 1.0f, nullptr);
                } else {
                    dc->DrawLine(D2D1::Point2F(mid, pillStart + m_m.pad), D2D1::Point2F(mid, pillEnd - m_m.pad), m_brSeparator.Get(), 1.0f, nullptr);
                }
            }
            continue;
        }

        const float bounce = m_anim.BounceOffset(static_cast<size_t>(i));
        const float drawn = L.baseLen * L.scale;
        float crossStart = (m_m.growSign > 0) ? anchor : anchor - drawn;
        crossStart += (m_m.growSign > 0 ? 1.0f : -1.0f) * bounce;   // bounce away from the dock edge

        D2D1_RECT_F iconRect = AlongRect(a, drawn, crossStart, drawn);

        // Drop target highlight (files dragged from Explorer onto this app)
        if (i == m_dropEntry && m_brHighlight) {
            D2D1_RECT_F hl = D2D1::RectF(iconRect.left - 4, iconRect.top - 4, iconRect.right + 4, iconRect.bottom + 4);
            dc->FillRoundedRectangle(D2D1::RoundedRect(hl, 10.0f, 10.0f), m_brHighlight.Get());
        }

        // Soft ground shadow under the icon (an elliptical radial gradient)
        if (s.iconShadows && m_brIconShadow) {
            D2D1_POINT_2F c;
            D2D1_MATRIX_3X2_F xform;
            if (m_m.vertical) {
                c = D2D1::Point2F(anchor, a + drawn * 0.5f);
                xform = D2D1::Matrix3x2F::Scale(drawn * 0.10f, drawn * 0.42f);
            } else {
                c = D2D1::Point2F(a + drawn * 0.5f, anchor);
                xform = D2D1::Matrix3x2F::Scale(drawn * 0.42f, drawn * 0.12f);
            }
            m_brIconShadow->SetTransform(xform * D2D1::Matrix3x2F::Translation(c.x, c.y));
            dc->FillEllipse(D2D1::Ellipse(c, 1.0f, 1.0f), m_brIconShadow.Get());
        }

        DrawEntry(dc, i, iconRect, L.scale);

        if (s.showRunningIndicators && EntryIsRunning(i)) {
            // macOS keeps it small (about 8% of the icon): dark on a light dock, light on a
            // dark one (m_brDot follows the theme).
            const float dotR = std::clamp(m_m.iconSize * 0.045f, 1.4f, 2.6f);
            const D2D1_POINT_2F c = m_m.vertical ? D2D1::Point2F(dotCross, a + drawn * 0.5f) : D2D1::Point2F(a + drawn * 0.5f, dotCross);
            if (m_brDot) dc->FillEllipse(D2D1::Ellipse(c, dotR, dotR), m_brDot.Get());
        }

        if (i == m_hovered && !L.sep) {
            tooltipEntry = i;
            // The bubble is anchored to the icon's slot in the *rest* layout, not to the
            // animated icon: on macOS it stays put while the pointer moves inside one icon.
            tooltipCenter = kShadow + m_layout[i].baseCenter;            // along the dock axis
            tooltipCross = restIconEdge;
        }
    }

    if (m_dragEntry >= 0 && m_dragEntry < n) {
        DrawDraggedIcon(dc);
        // The bubble follows the dragged icon (macOS shows "Remove" once it is off the dock).
        const float half = m_m.iconSize * kDragScale * 0.5f;
        tooltipEntry = m_dragEntry;
        tooltipCenter = kShadow + m_dragCursorAlong;
        tooltipCross = m_m.vertical ? (m_m.right ? m_dragCursorCross - half : m_dragCursorCross + half)
                                    : m_dragCursorCross - half - 6.0f;
    }

    if (tooltipEntry >= 0) {
        DrawTooltip(dc, tooltipEntry, tooltipCenter, tooltipCross);
    }

    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    const HRESULT hr = dc->EndDraw();
    m_lastEndDrawHr = hr;
    if (hr == D2DERR_RECREATE_TARGET) {
        ND_LOGW(L"EndDraw: D2DERR_RECREATE_TARGET - recreating the device resources");
        DiscardDeviceResources();
        return;
    }
    if (FAILED(hr)) Fail(L"ID2D1DeviceContext::EndDraw", hr);
    if (m_presentation == Presentation::Layered) {
        m_lastPresentHr = S_OK;
        const bool shown = PresentLayered();
        if (FAILED(hr) || !shown || m_frameLogs < 3) {
            ++m_frameLogs;
            ND_LOGI(Format(L"frame #%u: %ux%u px, EndDraw=0x%08lX UpdateLayeredWindow=%ls", m_frames, m_width, m_height,
                           static_cast<unsigned long>(hr), shown ? L"ok" : L"FAILED"));
            if (m_frameLogs == 1 && shown) ND_STEP(L"first frame presented");
        }
        if (shown && hr == S_OK) ++m_frames;
        return;
    }
    if (m_swapChain) {
        const HRESULT pr = m_swapChain->Present(0, 0);
        m_lastPresentHr = pr;
        if (pr == DXGI_ERROR_DEVICE_REMOVED || pr == DXGI_ERROR_DEVICE_RESET) {
            Fail(L"IDXGISwapChain::Present", pr);
            DiscardDeviceResources();
        } else if (SUCCEEDED(pr) && hr == S_OK) {
            ++m_frames;   // a complete frame reached the screen
        }
        if (FAILED(hr) || FAILED(pr) || m_frameLogs < 3) {
            ++m_frameLogs;
            ND_LOGI(Format(L"frame #%u: %ux%u px, EndDraw=0x%08lX Present=0x%08lX%ls", m_frames, m_width, m_height,
                           static_cast<unsigned long>(hr), static_cast<unsigned long>(pr),
                           pr == DXGI_STATUS_OCCLUDED ? L"  <- DXGI_STATUS_OCCLUDED: the window is hidden or fully covered, nothing reaches the screen" : L""));
            if (m_frameLogs == 1 && SUCCEEDED(pr)) ND_STEP(L"first frame presented");
        }
    }
}

std::wstring DockRenderer::Diagnostics() const {
    std::wstring s = L"adapter=" + (m_adapterName.empty() ? std::wstring(L"?") : m_adapterName);
    s += L", d3d=" + std::wstring(m_d3d ? L"ok" : L"none") + L", context=" + std::wstring(m_dc ? L"ok" : L"none") +
         L", target=" + std::wstring(m_target ? L"ok" : L"none") + L", swapChain=" + std::wstring(m_swapChain ? L"ok" : L"none");
    s += Format(L", back buffer %ux%u, dpi %u, mode=%ls (%ls), transparent=%ls, fill brush=%ls, entries=%d, lastEndDraw=0x%08lX, lastPresent=0x%08lX",
                m_width, m_height, m_dpi, SwapChainModeName(m_activeMode),
                m_presentation == Presentation::Layered ? L"layered window" : L"swap chain", m_transparent ? L"yes" : L"no",
                m_brFill ? L"ok" : L"MISSING", m_model ? m_model->Count() : 0,
                static_cast<unsigned long>(m_lastEndDrawHr), static_cast<unsigned long>(m_lastPresentHr));
    return s;
}

void DockRenderer::DrawPill(ID2D1DeviceContext* dc, const D2D1_RECT_F& pill, float radius) {
    // Drop shadow (pre-blurred bitmap stretched over the fixed pill).
    if (m_shadowBitmap) {
        D2D1_RECT_F target = D2D1::RectF(pill.left - kShadow, pill.top - kShadow, pill.right + kShadow, pill.bottom + kShadow);
        dc->DrawImage(m_shadowBitmap.Get(), D2D1::Point2F(target.left, target.top),
                      D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_SOURCE_OVER);
    }

    if (m_brFill) dc->FillRoundedRectangle(D2D1::RoundedRect(pill, radius, radius), m_brFill.Get());
    if (m_brBorder) {
        m_brBorder->SetTransform(D2D1::Matrix3x2F::Scale(1.0f, pill.bottom - pill.top) * D2D1::Matrix3x2F::Translation(0, pill.top));
        dc->DrawRoundedRectangle(D2D1::RoundedRect(pill, radius, radius), m_brBorder.Get(), 1.0f, nullptr);
    }
}

void DockRenderer::DrawEntry(ID2D1DeviceContext* dc, int i, const D2D1_RECT_F& iconRect, float scale) {
    (void)scale;
    const DockEntry& e = m_model->At(i);
    const float alpha = (e.kind == DockEntryKind::SettingsButton) ? (0.62f + 0.38f * m_anim.Hover(static_cast<size_t>(i))) : 1.0f;

    if (e.kind == DockEntryKind::SettingsButton) {
        DrawGearGlyph(dc, iconRect, alpha);
        return;
    }

    std::wstring target;
    if (e.kind == DockEntryKind::Item) {
        const auto& items = m_config.Items();
        if (e.itemIndex < static_cast<int>(items.size())) target = items[static_cast<size_t>(e.itemIndex)].targetPath;
    }
    if (IStartsWith(target, L"special:start")) {
        DrawStartGlyph(dc, iconRect);
        return;
    }
    if (IStartsWith(target, L"special:showdesktop")) {
        DrawDesktopGlyph(dc, iconRect);
        return;
    }
    if (IStartsWith(target, L"special:clock")) {
        DrawClock(dc, iconRect);          // a live clock & date box instead of an icon
        return;
    }

    const IconSource src = EntryIconSource(i);
    ID2D1Bitmap1* bmp = nullptr;
    if (src.kind != IconSource::Kind::None) {
        bmp = m_icons.GetBitmap(dc, src, m_m.iconPx, static_cast<float>(m_dpi));
    }
    if (bmp) {
        dc->DrawBitmap(bmp, iconRect, alpha, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        return;
    }

    // Vector fallbacks
    if (IStartsWith(target, L"ms-settings:")) {
        DrawGearGlyph(dc, iconRect, alpha);
        return;
    }
    std::wstring name = EntryName(i);
    std::wstring letter = name.empty() ? L"?" : name.substr(0, 1);
    if (letter[0] == L' ' ) letter = L"?";
    DrawLetterTile(dc, iconRect, letter);
}

void DockRenderer::DrawGearGlyph(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect, float alpha) {
    if (m_hasMdl2 && m_glyphFormat) {
        IDWriteTextLayout* layout = TextLayout(L"\uE713", m_glyphFormat.Get(), 200.0f, m_letterLayout, m_letterKey);
        if (layout) {
            DWRITE_TEXT_METRICS m{};
            layout->GetMetrics(&m);
            const float targetH = (rect.bottom - rect.top) * 0.48f;
            const float f = (m.height > 0.0f) ? targetH / m.height : 1.0f;
            const float cx = (rect.left + rect.right) * 0.5f, cy = (rect.top + rect.bottom) * 0.5f + targetH * 0.08f;
            D2D1_MATRIX_3X2_F t = D2D1::Matrix3x2F::Scale(f, f) * D2D1::Matrix3x2F::Translation(cx - m.width * f * 0.5f, cy - m.height * f * 0.5f);
            D2D1_MATRIX_3X2_F cur{};
            dc->GetTransform(&cur);
            dc->SetTransform(t * cur);
            if (m_brText) dc->DrawTextLayout(D2D1::Point2F(0, 0), layout, m_brText.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
            dc->SetTransform(cur);
            return;
        }
    }
    DrawGearVector(dc, rect, alpha);
}

void DockRenderer::DrawGearVector(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect, float alpha) {
    (void)alpha;
    const float cx = (rect.left + rect.right) * 0.5f, cy = (rect.top + rect.bottom) * 0.5f;
    const float R = (rect.right - rect.left) * 0.26f;
    if (R <= 0.5f || !m_brText || !m_brFill) return;
    ComPtr<ID2D1SolidColorBrush> brush;
    dc->CreateSolidColorBrush(D2D1::ColorF(m_dark ? 1.0f : 0.0f, m_dark ? 1.0f : 0.0f, m_dark ? 1.0f : 0.0f, alpha), brush.GetAddressOf());
    if (!brush) return;
    D2D1_MATRIX_3X2_F saved{};
    dc->GetTransform(&saved);
    for (int k = 0; k < 8; ++k) {
        const float ang = static_cast<float>(k) * 0.785398f;
        D2D1_MATRIX_3X2_F t = D2D1::Matrix3x2F::Rotation(ang * 57.29578f, D2D1::Point2F(cx, cy));
        dc->SetTransform(t * saved);
        D2D1_RECT_F tooth = D2D1::RectF(cx - R * 0.22f, cy - R * 1.35f, cx + R * 0.22f, cy - R * 0.75f);
        dc->FillRectangle(tooth, brush.Get());
    }
    dc->SetTransform(saved);
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), R, R), brush.Get());
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), R * 0.42f, R * 0.42f), m_brFill.Get());
}

void DockRenderer::DrawStartGlyph(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect) {
    if (!m_brStart) return;
    const float size = std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.56f;
    const float gap = size * 0.08f;
    const float half = (size - gap) * 0.5f;
    const float cx = (rect.left + rect.right) * 0.5f, cy = (rect.top + rect.bottom) * 0.5f;
    dc->FillRectangle(D2D1::RectF(cx - half - gap * 0.5f, cy - half - gap * 0.5f, cx - gap * 0.5f, cy - gap * 0.5f), m_brStart.Get());
    dc->FillRectangle(D2D1::RectF(cx + gap * 0.5f, cy - half - gap * 0.5f, cx + half + gap * 0.5f, cy - gap * 0.5f), m_brStart.Get());
    dc->FillRectangle(D2D1::RectF(cx - half - gap * 0.5f, cy + gap * 0.5f, cx - gap * 0.5f, cy + half + gap * 0.5f), m_brStart.Get());
    dc->FillRectangle(D2D1::RectF(cx + gap * 0.5f, cy + gap * 0.5f, cx + half + gap * 0.5f, cy + half + gap * 0.5f), m_brStart.Get());
}

// "Show Desktop": a monitor outline with a filled screen and a small stand.
void DockRenderer::DrawDesktopGlyph(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect) {
    if (!m_brText || !m_brTile) return;
    const float size = std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.60f;
    const float cx = (rect.left + rect.right) * 0.5f, cy = (rect.top + rect.bottom) * 0.5f;
    const float w = size, h = size * 0.68f;
    const D2D1_RECT_F screen = D2D1::RectF(cx - w * 0.5f, cy - h * 0.5f - size * 0.06f, cx + w * 0.5f, cy + h * 0.5f - size * 0.06f);
    const float r = size * 0.06f;
    dc->FillRoundedRectangle(D2D1::RoundedRect(screen, r, r), m_brTile.Get());
    dc->DrawRoundedRectangle(D2D1::RoundedRect(screen, r, r), m_brText.Get(), std::max(1.0f, size * 0.04f), nullptr);
    const D2D1_RECT_F stand = D2D1::RectF(cx - size * 0.04f, screen.bottom, cx + size * 0.04f, screen.bottom + size * 0.10f);
    dc->FillRectangle(stand, m_brText.Get());
    const D2D1_RECT_F base = D2D1::RectF(cx - size * 0.22f, screen.bottom + size * 0.10f, cx + size * 0.22f, screen.bottom + size * 0.14f);
    dc->FillRectangle(base, m_brText.Get());
}

void DockRenderer::DrawLetterTile(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect, const std::wstring& letter) {
    const float r = std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.22f;
    if (m_brTile) dc->FillRoundedRectangle(D2D1::RoundedRect(rect, r, r), m_brTile.Get());
    if (m_brText && m_letterFormat) {
        IDWriteTextLayout* layout = TextLayout(letter, m_letterFormat.Get(), 1000.0f, m_letterLayout, m_letterKey);
        if (layout) {
            dc->DrawTextLayout(D2D1::Point2F(rect.left, rect.top + (rect.bottom - rect.top) * 0.04f), layout, m_brText.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
        }
    }
}

void DockRenderer::DrawTooltip(ID2D1DeviceContext* dc, int entry, float alongCenter, float iconCross) {
    const auto& s = m_config.Settings();
    const bool draggingOut = (m_dragEntry >= 0 && m_dragOutside);
    if (!s.enableTooltips && !draggingOut) return;

    std::wstring text = draggingOut ? L"Remove" : EntryName(entry);
    if (!draggingOut && IsClockEntry(entry)) {          // hovering the clock shows the full date
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t buf[128] = { 0 };
        if (GetDateFormatW(LOCALE_USER_DEFAULT, DATE_LONGDATE, &st, nullptr, buf, 128) > 0) text = buf;
    }
    if (text.empty()) return;

    // macOS sizes the bubble to the whole name and only shortens it when the screen cannot
    // hold it: measure against the window instead of a fixed width (which cut long names).
    const float winW = Dip(m_width, m_dpi), winH = Dip(m_height, m_dpi);
    const float maxText = std::max(48.0f, winW - 4.0f - 2 * kTooltipPadX);
    IDWriteTextLayout* layout = TextLayout(text, m_tipFormat.Get(), maxText, m_tipLayout, m_tipKey);
    if (!layout) return;

    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);

    // The bubble follows the dock axis: above the icon on a bottom dock, beside it on a left/right
    // dock (macOS names the icon on every edge), and it always stays inside the window.
    const float w = metrics.width + 2 * kTooltipPadX;
    const float h = metrics.height + 2 * kTooltipPadY;
    float left = 0, top = 0;
    if (m_m.vertical) {
        top = std::clamp(alongCenter - h * 0.5f, 2.0f, std::max(2.0f, winH - h - 2.0f));
        left = m_m.right ? (iconCross - kTooltipGap - w) : (iconCross + kTooltipGap);
        left = std::clamp(left, 2.0f, std::max(2.0f, winW - w - 2.0f));
    } else {
        left = std::clamp(alongCenter - w * 0.5f, 2.0f, std::max(2.0f, winW - w - 2.0f));
        top = std::max(0.0f, iconCross - kTooltipGap - h);
    }

    if (m_presentation == Presentation::Layered) {
        // No swap chain: the frame is read back into a DIB, so the label is painted with GDI
        // there (PresentLayered -> DrawTooltipGdi). Only the geometry is computed here.
        m_tipRectPx.left   = Px(left, m_dpi);
        m_tipRectPx.top    = Px(top, m_dpi);
        m_tipRectPx.right  = Px(left + w, m_dpi);
        m_tipRectPx.bottom = Px(top + h, m_dpi);
        m_tipText = text;
        if (m_tipLogs++ < 2) {
            ND_LOGI(Format(L"tooltip (layered/GDI): \"%ls\" box=%ldx%ld px at %ld,%ld", text.c_str(),
                           m_tipRectPx.right - m_tipRectPx.left, m_tipRectPx.bottom - m_tipRectPx.top,
                           m_tipRectPx.left, m_tipRectPx.top));
        }
        return;
    }

    if (!m_brTipBg || !m_brTipText) return;
    const D2D1_RECT_F box = D2D1::RectF(left, top, left + w, top + h);
    dc->FillRoundedRectangle(D2D1::RoundedRect(box, h * 0.5f, h * 0.5f), m_brTipBg.Get());
    dc->DrawTextLayout(D2D1::Point2F(left + kTooltipPadX, top + kTooltipPadY), layout, m_brTipText.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
    if (m_tipLogs++ < 2) {
        ND_LOGI(Format(L"tooltip (Direct2D): \"%ls\" box=%.0fx%.0f dip, dark=%ls, textBrush=%ls", text.c_str(), w, h,
                       m_dark ? L"yes" : L"no", m_brTipText ? L"ok" : L"MISSING"));
    }
}

// GDI tooltip on the layered path. GDI writes alpha = 0 into a 32-bit DIB, so the bubble is
// composited into the DIB by hand (premultiplied, like DrawClockGdi) and only the pixels GDI
// changed afterwards are made opaque. That keeps the bubble as translucent as the Direct2D one
// instead of turning it into a solid block.
void DockRenderer::DrawTooltipGdi() {
    if (m_tipText.empty() || !m_memDc || !m_dibBits) return;
    const RECT r = m_tipRectPx;
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 2 || h <= 2) return;
    const LONG x0 = std::max<LONG>(0, r.left), x1 = std::min<LONG>(r.right, static_cast<LONG>(m_width));
    const LONG y0 = std::max<LONG>(0, r.top),  y1 = std::min<LONG>(r.bottom, static_cast<LONG>(m_height));
    if (x1 - x0 <= 2 || y1 - y0 <= 2) return;

    const int diameter = std::max(4, h);                       // CreateRoundRectRgn takes the diameter
    HRGN rgn = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, diameter, diameter);

    // 1. translucent bubble, composited "over" what Direct2D already rendered
    const float a  = m_dark ? 0.86f : 0.94f;                  // the alpha of m_brTipBg
    const float pb = m_dark ? 0.14f : 0.99f;                  // DIB channel order: B, G, R
    const float pg = m_dark ? 0.12f : 0.98f;
    const float pr = m_dark ? 0.12f : 0.98f;
    std::vector<unsigned char> before(static_cast<size_t>(x1 - x0) * static_cast<size_t>(y1 - y0) * 4u);
    for (LONG y = y0; y < y1; ++y) {
        unsigned char* row = m_dibBits + static_cast<size_t>(y) * m_width * 4u;
        unsigned char* snap = before.data() + static_cast<size_t>(y - y0) * static_cast<size_t>(x1 - x0) * 4u;
        for (LONG x = x0; x < x1; ++x) {
            unsigned char* px = row + static_cast<size_t>(x) * 4u;
            if (!rgn || !PtInRegion(rgn, static_cast<int>(x), static_cast<int>(y))) {
                snap[0] = px[0]; snap[1] = px[1]; snap[2] = px[2]; snap[3] = px[3];
                snap += 4;
                continue;
            }
            const float dstA = px[3] / 255.0f;
            px[0] = static_cast<unsigned char>(pb * a * 255.0f + px[0] * (1.0f - a));
            px[1] = static_cast<unsigned char>(pg * a * 255.0f + px[1] * (1.0f - a));
            px[2] = static_cast<unsigned char>(pr * a * 255.0f + px[2] * (1.0f - a));
            px[3] = static_cast<unsigned char>((a + dstA * (1.0f - a)) * 255.0f);
            snap[0] = px[0]; snap[1] = px[1]; snap[2] = px[2]; snap[3] = px[3];
            snap += 4;
        }
    }

    // 2. the label with GDI, clipped to the rounded bubble
    if (!m_tipFont) {
        LOGFONTW lf{};
        lf.lfHeight = -MulDiv(12, static_cast<int>(m_dpi), 96);
        lf.lfWeight = FW_NORMAL;
        lf.lfQuality = ANTIALIASED_QUALITY;
        wcscpy(lf.lfFaceName, L"Segoe UI");
        m_tipFont = CreateFontIndirectW(&lf);
        if (!m_tipFont) m_tipFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }
    const int saved = SaveDC(m_memDc);
    if (rgn) SelectClipRgn(m_memDc, rgn);
    SetBkMode(m_memDc, TRANSPARENT);
    SetTextColor(m_memDc, m_dark ? RGB(246, 246, 249) : RGB(24, 24, 28));
    SelectObject(m_memDc, m_tipFont);
    RECT tr = r;
    tr.left  += MulDiv(kTooltipPadX, static_cast<int>(m_dpi), 96);
    tr.right -= MulDiv(kTooltipPadX, static_cast<int>(m_dpi), 96);
    DrawTextW(m_memDc, m_tipText.c_str(), -1, &tr,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    RestoreDC(m_memDc, saved);
    if (rgn) DeleteObject(rgn);

    // 3. everything GDI changed becomes opaque (premultiplied colour, full alpha)
    for (LONG y = y0; y < y1; ++y) {
        unsigned char* row = m_dibBits + static_cast<size_t>(y) * m_width * 4u;
        const unsigned char* snap = before.data() + static_cast<size_t>(y - y0) * static_cast<size_t>(x1 - x0) * 4u;
        for (LONG x = x0; x < x1; ++x, snap += 4) {
            unsigned char* px = row + static_cast<size_t>(x) * 4u;
            if (px[0] != snap[0] || px[1] != snap[1] || px[2] != snap[2]) px[3] = 255;
        }
    }
}

// ---------------------------------------------------------------------------
// Clock & date entry ("special:clock")
// ---------------------------------------------------------------------------
bool DockRenderer::IsClockEntry(int i) const {
    if (!m_model || !m_model->IsValid(i)) return false;
    const DockEntry& e = m_model->At(i);
    if (e.kind != DockEntryKind::Item) return false;
    const auto& items = m_config.Items();
    if (e.itemIndex < 0 || e.itemIndex >= static_cast<int>(items.size())) return false;
    return _wcsicmp(items[static_cast<size_t>(e.itemIndex)].targetPath.c_str(), L"special:clock") == 0;
}

void DockRenderer::UpdateClockStrings() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const long long stamp = (((static_cast<long long>(st.wYear) * 13 + st.wMonth) * 32 + st.wDay) * 24 + st.wHour) * 60 + st.wMinute;
    if (stamp == m_clockStamp) return;
    m_clockStamp = stamp;
    wchar_t t[64] = { 0 }, d[64] = { 0 };
    GetTimeFormatW(LOCALE_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, t, 64);
    // A full numeric year does not fit on a one-icon tile. Use the locale's day/month
    // ordering and abbreviated month; hovering the tile still shows the full date.
    wchar_t dateOrder[4] = {};
    GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_IDATE, dateOrder, 4);
    const wchar_t* shortDate = dateOrder[0] == L'0' ? L"MMM d" : L"d MMM";
    GetDateFormatW(LOCALE_USER_DEFAULT, 0, &st, shortDate, d, 64);
    m_clockTime = t;
    m_clockDate = d;
}

void DockRenderer::EnsureClockFormats(float tileSize) {
    const float iconSize = tileSize;
    if (m_clockTimeFormat && m_clockDateFormat && std::fabs(m_clockFormatSize - iconSize) < 0.01f) return;
    m_clockFormatSize = iconSize;
    m_clockTimeFormat.Reset();
    m_clockDateFormat.Reset();
    m_dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                               DWRITE_FONT_STRETCH_NORMAL, std::max(5.0f, iconSize * 0.26f), L"en-US",
                               m_clockTimeFormat.GetAddressOf());
    m_dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                               DWRITE_FONT_STRETCH_NORMAL, std::max(5.0f, iconSize * 0.17f), L"en-US",
                               m_clockDateFormat.GetAddressOf());
    for (IDWriteTextFormat* f : { m_clockTimeFormat.Get(), m_clockDateFormat.Get() }) {
        if (!f) continue;
        f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
}

void DockRenderer::DrawClock(ID2D1DeviceContext* dc, const D2D1_RECT_F& iconRect) {
    UpdateClockStrings();
    const float w = iconRect.right - iconRect.left, h = iconRect.bottom - iconRect.top;
    const float inset = std::min(w, h) * 0.02f;
    const D2D1_RECT_F box{ iconRect.left + inset, iconRect.top + inset, iconRect.right - inset, iconRect.bottom - inset };
    const float radius = std::min(w, h) * 0.22f;

    if (m_presentation == Presentation::Layered) {
        // Only the geometry is needed here: box and text are painted with GDI into the DIB by
        // PresentLayered -> DrawClockGdi (DirectWrite glyphs do not show up on this path).
        RECT rect{ Px(box.left, m_dpi), Px(box.top, m_dpi), Px(box.right, m_dpi), Px(box.bottom, m_dpi) };
        const float hide = m_anim.HideOffset();
        if (hide > 0.0005f) {
            const int offset = Px(hide * (m_m.vertical ? m_width : m_height), m_dpi);
            OffsetRect(&rect, m_m.vertical ? (m_m.right ? offset : -offset) : 0,
                       m_m.vertical ? 0 : offset);
        }
        m_clockRectsPx.push_back(rect);
        return;
    }

    EnsureClockFormats(h);
    if (m_brClockBox)    dc->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), m_brClockBox.Get());
    if (m_brClockBorder) dc->DrawRoundedRectangle(D2D1::RoundedRect(box, radius, radius), m_brClockBorder.Get(), 1.0f);

    // Fit each line to the tile; locale-dependent time strings may include AM/PM.
    const float pad = w * 0.07f;
    const float available = std::max(1.0f, w - 2 * pad);
    auto drawLine = [&](const std::wstring& text, IDWriteTextFormat* format, float y, float height) {
        if (!format || !m_brTipText) return;
        ComPtr<IDWriteTextLayout> layout;
        // Measure unconstrained, then shrink the font instead of clipping or adding ellipses.
        if (FAILED(m_dwrite->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                             format, 2048.0f, height, layout.GetAddressOf()))) return;
        DWRITE_TEXT_METRICS metrics{};
        if (SUCCEEDED(layout->GetMetrics(&metrics)) && metrics.widthIncludingTrailingWhitespace > available) {
            const float size = format->GetFontSize() * available / metrics.widthIncludingTrailingWhitespace;
            DWRITE_TEXT_RANGE range{0, static_cast<UINT32>(text.size())};
            layout->SetFontSize(std::max(4.0f, size), range);
        }
        layout->SetMaxWidth(available);
        dc->DrawTextLayout(D2D1::Point2F(box.left + pad, y), layout.Get(), m_brTipText.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    const float mid = box.top + h * 0.53f;
    drawLine(m_clockTime, m_clockTimeFormat.Get(), box.top + h * 0.10f, h * 0.43f);
    drawLine(m_clockDate, m_clockDateFormat.Get(), mid, h * 0.31f);
}

// Layered path: the box is composited per pixel (so it stays translucent like the Direct2D
// version) and the two labels are painted with GDI on top. GDI writes alpha = 0 into a 32-bit
// DIB, therefore every pixel it touched is made opaque afterwards - which is exactly what the
// glyph pixels should be.
void DockRenderer::DrawClockGdi(const RECT& r) {
    if (m_clockTime.empty() || !m_memDc || !m_dibBits) return;
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (w < 10 || h < 10) return;

    const int timePx = std::max(8, static_cast<int>(h * 0.26f));
    const int datePx = std::max(6, static_cast<int>(h * 0.17f));
    if (!m_clockTimeFont || m_clockTimePx != timePx || m_clockDatePx != datePx) {
        if (m_clockTimeFont) { DeleteObject(m_clockTimeFont); m_clockTimeFont = nullptr; }
        if (m_clockDateFont) { DeleteObject(m_clockDateFont); m_clockDateFont = nullptr; }
        LOGFONTW lf{};
        lf.lfWeight = FW_SEMIBOLD;
        lf.lfQuality = ANTIALIASED_QUALITY;
        wcscpy(lf.lfFaceName, L"Segoe UI");
        lf.lfHeight = -timePx;
        m_clockTimeFont = CreateFontIndirectW(&lf);
        lf.lfWeight = FW_NORMAL;
        lf.lfHeight = -datePx;
        m_clockDateFont = CreateFontIndirectW(&lf);
        m_clockTimePx = timePx;
        m_clockDatePx = datePx;
    }

    const int radius = std::max(3, static_cast<int>(std::min(w, h) * 0.22f));
    HRGN rgn = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, radius * 2, radius * 2);
    const LONG x0 = std::max<LONG>(0, r.left), x1 = std::min<LONG>(r.right, static_cast<LONG>(m_width));
    const LONG y0 = std::max<LONG>(0, r.top),  y1 = std::min<LONG>(r.bottom, static_cast<LONG>(m_height));
    if (x1 <= x0 || y1 <= y0) { if (rgn) DeleteObject(rgn); return; }

    // 1. translucent panel, composited "over" what Direct2D already rendered
    const float a = m_dark ? 0.12f : 0.07f;
    const float pr = m_dark ? 1.0f : 0.0f, pg = m_dark ? 1.0f : 0.0f, pb = m_dark ? 1.0f : 0.0f;
    std::vector<unsigned char> before(static_cast<size_t>(x1 - x0) * static_cast<size_t>(y1 - y0) * 4u);
    for (LONG y = y0; y < y1; ++y) {
        unsigned char* row = m_dibBits + static_cast<size_t>(y) * m_width * 4u;
        unsigned char* snap = before.data() + static_cast<size_t>(y - y0) * static_cast<size_t>(x1 - x0) * 4u;
        for (LONG x = x0; x < x1; ++x) {
            unsigned char* px = row + static_cast<size_t>(x) * 4u;
            if (rgn && !PtInRegion(rgn, static_cast<int>(x), static_cast<int>(y))) {
                snap[0] = px[0]; snap[1] = px[1]; snap[2] = px[2]; snap[3] = px[3];
                snap += 4;
                continue;
            }
            const float dstA = px[3] / 255.0f;
            px[0] = static_cast<unsigned char>(pb * a * 255.0f + px[0] * (1.0f - a));
            px[1] = static_cast<unsigned char>(pg * a * 255.0f + px[1] * (1.0f - a));
            px[2] = static_cast<unsigned char>(pr * a * 255.0f + px[2] * (1.0f - a));
            px[3] = static_cast<unsigned char>((a + dstA * (1.0f - a)) * 255.0f);
            // Snapshot the composited panel, not the original frame: only text pixels
            // should become opaque after GDI has drawn the labels.
            snap[0] = px[0]; snap[1] = px[1]; snap[2] = px[2]; snap[3] = px[3];
            snap += 4;
        }
    }

    // 2. labels with GDI, clipped to the rounded box
    const int saved = SaveDC(m_memDc);
    if (rgn) SelectClipRgn(m_memDc, rgn);
    SetBkMode(m_memDc, TRANSPARENT);
    SetTextColor(m_memDc, m_dark ? RGB(246, 246, 249) : RGB(28, 28, 32));
    HFONT tf = m_clockTimeFont ? m_clockTimeFont : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    HFONT df = m_clockDateFont ? m_clockDateFont : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    const int pad = std::max(1, w * 7 / 100);
    const int mid = r.top + (h * 53) / 100;
    RECT tr{ r.left + pad, r.top + (h * 10) / 100, r.right - pad, mid };
    RECT dr{ r.left + pad, mid, r.right - pad, r.top + (h * 84) / 100 };
    const HGDIOBJ oldFont = SelectObject(m_memDc, tf);
    auto drawFitted = [&](const std::wstring& text, HFONT font, RECT bounds, int weight) {
        SelectObject(m_memDc, font);
        SIZE extent{};
        GetTextExtentPoint32W(m_memDc, text.c_str(), static_cast<int>(text.size()), &extent);
        HFONT smaller = nullptr;
        if (extent.cx > bounds.right - bounds.left && extent.cx > 0) {
            LOGFONTW lf{};
            if (GetObjectW(font, sizeof(lf), &lf)) {
                lf.lfHeight = -std::max(4, MulDiv(std::abs(lf.lfHeight), bounds.right - bounds.left, extent.cx));
                lf.lfWeight = weight;
                smaller = CreateFontIndirectW(&lf);
                if (smaller) SelectObject(m_memDc, smaller);
            }
        }
        DrawTextW(m_memDc, text.c_str(), -1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (smaller) { SelectObject(m_memDc, font); DeleteObject(smaller); }
    };
    drawFitted(m_clockTime, tf, tr, FW_SEMIBOLD);
    drawFitted(m_clockDate, df, dr, FW_NORMAL);
    SelectObject(m_memDc, oldFont);
    RestoreDC(m_memDc, saved);

    // 3. everything GDI changed becomes opaque (premultiplied colour, full alpha)
    for (LONG y = y0; y < y1; ++y) {
        unsigned char* row = m_dibBits + static_cast<size_t>(y) * m_width * 4u;
        const unsigned char* snap = before.data() + static_cast<size_t>(y - y0) * static_cast<size_t>(x1 - x0) * 4u;
        for (LONG x = x0; x < x1; ++x, snap += 4) {
            unsigned char* px = row + static_cast<size_t>(x) * 4u;
            if (px[0] != snap[0] || px[1] != snap[1] || px[2] != snap[2]) px[3] = 255;
        }
    }
    if (rgn) DeleteObject(rgn);
}

void DockRenderer::DrawDraggedIcon(ID2D1DeviceContext* dc) {
    const int i = m_dragEntry;
    if (i < 0 || !m_model || i >= m_model->Count()) return;
    const float size = m_m.iconSize * kDragScale * (1.0f + 0.10f * m_anim.Lift(static_cast<size_t>(i)));
    const float along = kShadow + m_dragCursorAlong - size * 0.5f;
    const float cross = m_dragCursorCross - size * 0.5f - 10.0f * m_anim.Lift(static_cast<size_t>(i));
    D2D1_RECT_F rect = AlongRect(along, size, cross, size);
    if (m_brIconShadow) {
        D2D1_POINT_2F c = D2D1::Point2F((rect.left + rect.right) * 0.5f, rect.bottom - size * 0.05f);
        if (!m_m.vertical) {
            m_brIconShadow->SetTransform(D2D1::Matrix3x2F::Scale(size * 0.5f, size * 0.14f) * D2D1::Matrix3x2F::Translation(c.x, c.y));
            dc->FillEllipse(D2D1::Ellipse(c, 1.0f, 1.0f), m_brIconShadow.Get());
        }
    }
    DrawEntry(dc, i, rect, 1.0f);
}

} // namespace NativeDock
