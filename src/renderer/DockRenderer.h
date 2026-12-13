#pragma once

#include "common/WinCompat.h"
#include "../config/ConfigManager.h"
#include "../icons/IconManager.h"
#include "../animation/AnimationEngine.h"
#include "DockModel.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <string>
#include <vector>

// DirectComposition: dcomp.h is only included by DockRenderer.cpp, here the names suffice.
// Declared at global scope, where dcomp.h defines them (IDCompositionDevice etc. are C structs).
struct IDCompositionDevice;
struct IDCompositionTarget;
struct IDCompositionVisual;

namespace NativeDock {

using Microsoft::WRL::ComPtr;

class ProcessMonitor;

struct DockPlacementPx {
    int width = 0, height = 0;
    int pillLeft = 0, pillTop = 0, pillRight = 0, pillBottom = 0;  // offsets from the window edges
};

// Draws the dock with Direct2D 1.1 (device context + DXGI flip-model swap chain, per-pixel alpha).
// All geometry is computed in DIPs along the dock axis ("along") and across it ("cross").
class DockRenderer {
public:
    DockRenderer(ConfigManager& config, IconManager& icons, AnimationEngine& anim);
    ~DockRenderer();

    bool Initialize(HWND hwnd);
    void Resize(UINT widthPx, UINT heightPx);
    void Render();
    void PrepareAnimation() { UpdateLayout(); } // set current targets before AnimationEngine::Step
    void NotifyDpiChanged();
    UINT Dpi() const { return m_dpi; }
    bool IsVertical() const { return m_m.vertical; }

    void SetModel(const DockModel* model, const ProcessMonitor* procs) { m_model = model; m_procs = procs; }
    void SetDark(bool dark) { if (m_dark != dark) { m_dark = dark; m_brushesDirty = true; m_shadowDirty = true; } }
    // Per-pixel alpha needs DWM composition; without it (e.g. a classic-theme / no-DWM session)
    // the swap chain is created opaque and the window is painted with a solid background.
    void SetTransparentWindow(bool on) { m_transparent = on; m_compositionRequested = on; }
    // Per-pixel alpha actually in use (false after an opaque fallback, see SwapChainMode).
    bool Transparent() const { return m_transparent; }

    // How the swap chain is presented. The dock tries the per-pixel-alpha paths in order and
    // falls back to an opaque window when the GPU/driver rejects them (seen on old Intel
    // drivers with CreateSwapChainForHwnd + DXGI_ALPHA_MODE_PREMULTIPLIED -> DXGI_ERROR_INVALID_CALL).
    enum class SwapChainMode { Auto, HwndSequential, HwndDiscard, Composition, Layered, Opaque };
    static bool ParseSwapChainMode(const wchar_t* name, SwapChainMode& out);
    static const wchar_t* SwapChainModeName(SwapChainMode mode);
    void SetPreferredSwapChain(SwapChainMode mode) { m_preferredMode = mode; }
    SwapChainMode ActiveSwapChainMode() const { return m_activeMode; }

    // How pixels reach the screen. Must be decided *before* the window is created, because the
    // window styles differ: a per-pixel-alpha swap chain needs WS_EX_NOREDIRECTIONBITMAP, the
    // layered path (GPU render -> read-back -> GDI UpdateLayeredWindow) needs WS_EX_LAYERED.
    // The layered path is the fallback for drivers that reject or ignore premultiplied swap
    // chains (seen on Intel HD 4400 with Windows build 26300): its alpha comes from DWM's
    // layered-window compositing, which does not involve the 3D driver at all.
    enum class Presentation { SwapChain, Layered };
    static Presentation DecidePresentation(SwapChainMode preferred, bool composed, bool safeMode, std::wstring* detail);
    void SetPresentation(Presentation p) { m_presentation = p; }
    Presentation GetPresentation() const { return m_presentation; }

    // Diagnostics: first error that stopped rendering, and whether a frame was ever presented.
    bool FramePresented() const { return m_frames > 0; }
    UINT FrameCount() const { return m_frames; }
    const std::wstring& LastError() const { return m_lastError; }
    // Diagnostics for nativedock.log: device, swap chain, target, brushes, last EndDraw/Present.
    std::wstring Diagnostics() const;

    // Interaction state -----------------------------------------------------------
    void SetHovered(int entry);
    void SetCursor(float alongDips, bool inside);
    void SetDrag(int dragEntry, int insertEntry, float cursorAlong, float cursorCross, bool outside);
    void SetDrop(int dropEntry, int insertEntry);

    // Geometry -----------------------------------------------------------------------
    DockPlacementPx GetDesiredSize(UINT dpi, int availableAlongPx);
    int   HitTest(float xPx, float yPx);
    int   HoverEntry(float xPx, float yPx);   // strict hit, else the nearest icon across a gap
    bool  IsInsidePill(float xPx, float yPx);
    float AlongFromPoint(float xPx, float yPx);
    float CrossFromPoint(float xPx, float yPx);
    int   InsertIndexForAlong(float alongDips, int excludeEntry);

    // Blur ---------------------------------------------------------------------------
    // The frosted glass is produced by DWM (accent blur-behind on the pill region, see
    // DockWindow::UpdateDwmBlur); the renderer only adapts the fill to whether it is active.
    void SetBlur(bool enabled) { if (m_blurEnabled != enabled) { m_blurEnabled = enabled; m_brushesDirty = true; } }
    // Live pill geometry (client pixels) of the last rendered frame - used as the blur mask.
    RECT PillClientRect() const { return m_livePill; }
    int  PillCornerRadiusPx() const { return m_livePillRadiusPx; }

private:
    struct Metrics {
        UINT dpi = 96;
        bool vertical = false;
        bool right = false;        // vertical dock on the right edge
        bool magnify = false;
        float maxMag = 1.0f;
        float range = 2.4f;
        float fit = 1.0f;
        float iconSize = 52, spacing = 12, pad = 10, sepW = 10;
        float sideMargin = 16, bottomMargin = 16;
        float maxOverflow = 0;     // how far icons may grow across the axis
        float magnifyExtra = 0;    // extra along length reserved for magnification
        float areaLen = 0;         // inner area length (between side margins)
        float content = 0;         // fitted, un-magnified content length
        float pillInner = 0;       // background length between its padding margins
        float baseStart = 0;       // along-offset where the unscaled content begins
        float pillCross = 0;       // pill thickness across the axis
        float tipReserve = 0;      // room beside a left/right dock for the tooltip bubble
        float crossStart = 0;      // pill start across the axis (window-relative)
        float windowCross = 0;     // total window size across the axis
        float alongLen = 0;        // total window size along the axis
        int growSign = -1;         // +1: icons grow toward +cross (right/down), -1: toward -cross
        UINT iconPx = 64;          // icon bitmap pixel size
        float radius = 24;
    };

    struct Layout {
        float along = 0;      // target position (area-relative DIPs)
        float len = 0;        // scaled length
        float scale = 1;
        bool sep = false;
        float baseAlong = 0;
        float baseCenter = 0;
        float baseLen = 0;
    };

    // Device
    bool CreateDeviceResources();
    bool CreateSwapChainWithFallback(IDXGIFactory2* factory);
    bool CreateLayeredTarget();
    bool CreateLayeredDib();
    bool PresentLayered();
    static bool ProbeHwndAlphaSwapChain(std::wstring& detail);
    bool TrySwapChain(IDXGIFactory2* factory, SwapChainMode mode);
    bool AttachCompositionVisual();
    void ReleaseComposition();
    void DiscardDeviceResources();
    bool Fail(const wchar_t* what, HRESULT hr);
    bool CreateTargetBitmap();
    void EnsureBrushes();
    void EnsureTextFormats();
    void EnsureShadowBitmap(const D2D1_RECT_F& pill, float radius);
    IDWriteTextLayout* TextLayout(const std::wstring& text, IDWriteTextFormat* format, float maxWidth,
                                  Microsoft::WRL::ComPtr<IDWriteTextLayout>& cache, std::wstring& key);

    // Layout
    void ComputeMetrics(UINT dpi, float availableAlongDips);
    void UpdateLayout();
    void UpdateMagnifyTargets();

    // Drawing
    D2D1_RECT_F AlongRect(float along, float len, float crossStart, float crossLen) const;
    D2D1_POINT_2F AlongPoint(float along, float cross) const;
    void DrawPill(ID2D1DeviceContext* dc, const D2D1_RECT_F& pill, float radius);
    void DrawEntry(ID2D1DeviceContext* dc, int i, const D2D1_RECT_F& iconRect, float scale);
    void DrawGearGlyph(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect, float alpha);
    void DrawGearVector(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect, float alpha);
    void DrawStartGlyph(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect);
    void DrawDesktopGlyph(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect);
    void DrawLetterTile(ID2D1DeviceContext* dc, const D2D1_RECT_F& rect, const std::wstring& letter);
    // `alongCenter` is the icon's centre along the dock axis, `iconCross` its edge across the axis
    // (its top on a bottom dock, the side facing the desktop on a left/right dock).
    void DrawTooltip(ID2D1DeviceContext* dc, int entry, float alongCenter, float iconCross);
    void DrawDraggedIcon(ID2D1DeviceContext* dc);

    std::wstring EntryName(int entry) const;
    IconSource EntryIconSource(int entry) const;
    bool EntryIsRunning(int entry) const;

    HWND m_hwnd = nullptr;
    UINT m_width = 0, m_height = 0;
    UINT m_dpi = 96;
    UINT m_frames = 0;
    bool m_transparent = true;
    bool m_compositionRequested = true;   // what the window asked for (restored after a device loss)
    std::wstring m_lastError;
    bool m_dark = true;
    bool m_brushesDirty = true;
    bool m_brushDark = false;
    bool m_brushBlur = false;
    float m_brushOpacity = -1.0f;
    bool m_shadowDirty = true;

    ConfigManager& m_config;
    IconManager& m_icons;
    AnimationEngine& m_anim;
    const DockModel* m_model = nullptr;
    const ProcessMonitor* m_procs = nullptr;

    ComPtr<ID2D1Factory1> m_factory;
    ComPtr<IDWriteFactory> m_dwrite;
    ComPtr<ID3D11Device> m_d3d;
    ComPtr<ID2D1Device> m_d2dDevice;
    ComPtr<IDXGISwapChain1> m_swapChain;
    // DirectComposition tree for a composition swap chain (raw pointers: dcomp.h is only
    // included by DockRenderer.cpp, so the types cannot be put into ComPtr here).
    // Layered presentation: the tooltip is painted with GDI into the DIB, because DirectWrite
    // glyphs do not reach the screen on the drivers that end up on this path at all.
    void DrawTooltipGdi();
    // "special:clock": a live clock & date box drawn by the dock instead of an icon
    bool  IsClockEntry(int i) const;
    void  DrawClock(ID2D1DeviceContext* dc, const D2D1_RECT_F& iconRect);
    void  DrawClockGdi(const RECT& rect);      // layered path: painted into the DIB with GDI
    void  EnsureClockFormats(float tileSize);
    void  UpdateClockStrings();
    std::vector<RECT> m_clockRectsPx;
    std::wstring m_clockTime, m_clockDate;
    long long m_clockStamp = -1;              // local year, month, day, hour and minute
    float m_clockFormatSize = -1.0f;
    ComPtr<IDWriteTextFormat> m_clockTimeFormat, m_clockDateFormat;
    ComPtr<ID2D1SolidColorBrush> m_brClockBox, m_brClockBorder;
    HFONT m_clockTimeFont = nullptr, m_clockDateFont = nullptr;
    int m_clockTimePx = 0, m_clockDatePx = 0;
    RECT m_tipRectPx{};
    std::wstring m_tipText;
    HFONT m_tipFont = nullptr;
    int m_tipLogs = 0;

    // Layered presentation (WS_EX_LAYERED + UpdateLayeredWindow)
    Presentation m_presentation = Presentation::SwapChain;
    ComPtr<ID3D11DeviceContext> m_d3dCtx;
    ComPtr<ID3D11Texture2D> m_layerTexture;      // D2D renders here
    ComPtr<ID3D11Texture2D> m_layerStaging;      // read-back copy
    HDC  m_memDc = nullptr;                      // memory DC with the DIB selected
    HBITMAP m_dib = nullptr;
    HGDIOBJ m_dibOld = nullptr;
    unsigned char* m_dibBits = nullptr;
    IDCompositionDevice*  m_dcomp = nullptr;
    IDCompositionTarget* m_dcompTarget = nullptr;
    IDCompositionVisual* m_dcompVisual = nullptr;
    SwapChainMode m_preferredMode = SwapChainMode::Auto;   // --render=<mode>
    SwapChainMode m_activeMode = SwapChainMode::Auto;      // what worked last time (device loss)
    ULONGLONG m_deviceRetryTick = 0;                        // back-off after a failed device creation
    ComPtr<ID2D1DeviceContext> m_dc;
    ComPtr<ID2D1Bitmap1> m_target;
    ComPtr<ID2D1Bitmap1> m_shadowBitmap;
    float m_availableAlongDips = 0.0f; // monitor work-area limit, not the padded window size
    RECT m_livePill{};      // pill rect of the last frame, client pixels
    int  m_livePillRadiusPx = 0;

    ComPtr<ID2D1SolidColorBrush> m_brFill, m_brText, m_brSeparator, m_brDot, m_brHighlight, m_brShadow,
                                 m_brStart, m_brTile, m_brTipBg, m_brTipText;
    ComPtr<ID2D1LinearGradientBrush> m_brBorder;
    ComPtr<ID2D1RadialGradientBrush> m_brIconShadow;
    ComPtr<IDWriteTextFormat> m_tipFormat, m_glyphFormat, m_letterFormat;
    ComPtr<IDWriteTextLayout> m_tipLayout, m_letterLayout;
    ComPtr<IDWriteInlineObject> m_ellipsis;   // "…" for a name that cannot fit on the screen
    std::wstring m_tipKey, m_letterKey;
    float m_letterFormatSize = 0;
    bool m_hasMdl2 = false;

    Metrics m_m;
    std::vector<Layout> m_layout;
    D2D1_RECT_F m_shadowRect{};
    float m_shadowRadius = -1;

    int m_hovered = -1;
    float m_cursorAlong = 0;
    bool m_cursorInside = false;
    int m_dragEntry = -1, m_insertEntry = -1;
    float m_dragCursorAlong = 0, m_dragCursorCross = 0;
    bool m_dragOutside = false;
    int m_dropEntry = -1, m_dropInsert = -1;
    bool m_blurEnabled = true;
    POINT m_origin{};   // window's screen origin, refreshed every frame
    // Diagnostics
    HRESULT m_lastEndDrawHr = S_OK;
    HRESULT m_lastPresentHr = S_OK;
    UINT m_frameLogs = 0;        // first frames are logged, then only failures
    UINT m_earlyLogs = 0;        // early-return reasons logged a few times
    UINT m_targetLogs = 0;
    std::wstring m_adapterName;
};

} // namespace NativeDock
