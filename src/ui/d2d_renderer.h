#pragma once

#include "core/common.h"
#include "core/manifest.h"

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>

#include <string>
#include <unordered_map>

namespace veil {

// Noir Glass Design Palette
namespace palette {
inline constexpr uint32_t kBgBase        = 0xFF0A0D14;
inline constexpr uint32_t kBgElevated    = 0xFF101521;
inline constexpr uint32_t kBgCard        = 0xFF151C2B;
inline constexpr uint32_t kBgCardHover   = 0xFF1C2538;
inline constexpr uint32_t kBgInput       = 0xFF0D111B;
inline constexpr uint32_t kBorderSubtle  = 0x1AFFFFFF;
inline constexpr uint32_t kBorderStrong  = 0x33A4C8FF;
inline constexpr uint32_t kTextPrimary   = 0xFFF3F6FC;
inline constexpr uint32_t kTextSecondary = 0xFF9AA7BD;
inline constexpr uint32_t kTextMuted     = 0xFF66738A;
inline constexpr uint32_t kAccentBlue    = 0xFF5EA8FF;
inline constexpr uint32_t kAccentViolet  = 0xFF8B5CF6;
inline constexpr uint32_t kDangerRose    = 0xFFF43F5E;
inline constexpr uint32_t kSuccessGreen  = 0xFF22C55E;
inline constexpr uint32_t kWarningAmber  = 0xFFF59E0B;
} // namespace palette

class D2DEngine {
public:
    D2DEngine() = default;
    ~D2DEngine() { Shutdown(); }

    D2DEngine(const D2DEngine&) = delete;
    D2DEngine& operator=(const D2DEngine&) = delete;

    bool Initialize();
    void Shutdown();
    bool IsReady() const noexcept { return d2dFactory_ && dwriteFactory_ && wicFactory_; }

    ID2D1Factory* D2DFactory() const noexcept { return d2dFactory_.Get(); }
    IDWriteFactory* DWriteFactory() const noexcept { return dwriteFactory_.Get(); }
    IWICImagingFactory* WicFactory() const noexcept { return wicFactory_.Get(); }

    ComPtr<IDWriteTextFormat> CreateTextFormat(
        float sizePx,
        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_REGULAR,
        DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        bool monospace = false,
        bool wordWrap = false) const;

    ComPtr<ID2D1SolidColorBrush> GetSolidBrush(ID2D1RenderTarget* rt, uint32_t argb) const;
    ComPtr<ID2D1SolidColorBrush> GetSolidBrush(ID2D1RenderTarget* rt, D2D1_COLOR_F color) const;
    void ClearRenderTargetCache(ID2D1RenderTarget* rt) noexcept;

    size_t TextFormatCacheSize() const noexcept { return textFormatCache_.size(); }
    size_t BrushCacheCount(ID2D1RenderTarget* rt) const noexcept;

    bool SaveBgraToPng(const std::wstring& path, int width, int height, const uint8_t* bgra) const;

private:
    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<IWICImagingFactory> wicFactory_;
    mutable std::unordered_map<uint64_t, ComPtr<IDWriteTextFormat>> textFormatCache_;
    mutable std::unordered_map<ID2D1RenderTarget*, std::unordered_map<uint32_t, ComPtr<ID2D1SolidColorBrush>>> solidBrushCache_;
};

// Premultiplied ARGB DIB + ID2D1DCRenderTarget for flicker-free UpdateLayeredWindow overlays
class LayeredSurface {
public:
    LayeredSurface() = default;
    ~LayeredSurface() { Release(); }

    LayeredSurface(const LayeredSurface&) = delete;
    LayeredSurface& operator=(const LayeredSurface&) = delete;

    bool EnsureSize(D2DEngine& engine, int width, int height);
    void Release();

    ID2D1DCRenderTarget* BeginDraw();
    bool EndDrawAndPresent(HWND hwnd, int screenX, int screenY, BYTE masterAlpha = 255);
    bool PresentOnly(HWND hwnd, int screenX, int screenY, BYTE masterAlpha = 255) const;
    bool EndDrawOnly();

    int Width() const noexcept { return width_; }
    int Height() const noexcept { return height_; }
    const uint8_t* PixelData() const noexcept { return static_cast<const uint8_t*>(bits_); }

private:
    D2DEngine* ownerEngine_ = nullptr;
    UniqueDc memDc_;
    UniqueGdiObj<HBITMAP> dib_;
    HGDIOBJ oldBmp_ = nullptr;
    void* bits_ = nullptr;
    ComPtr<ID2D1DCRenderTarget> rt_;
    int width_ = 0;
    int height_ = 0;
};

// Hardware-accelerated ID2D1HwndRenderTarget wrapper for frameless DWM rounded windows
class HwndCanvas {
public:
    HwndCanvas() = default;
    ~HwndCanvas() { Release(); }

    HwndCanvas(const HwndCanvas&) = delete;
    HwndCanvas& operator=(const HwndCanvas&) = delete;

    bool EnsureTarget(D2DEngine& engine, HWND hwnd, int width, int height);
    void Resize(int width, int height);
    void Release();

    ID2D1HwndRenderTarget* BeginDraw();
    bool EndDraw(); // Returns false if target was lost and released

    int Width() const noexcept { return width_; }
    int Height() const noexcept { return height_; }

private:
    D2DEngine* ownerEngine_ = nullptr;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    int width_ = 0;
    int height_ = 0;
};

// Zero-allocation axis-aligned rectangular clip guard for fast scroll viewports
class ScopedAxisClip {
public:
    ScopedAxisClip(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect) noexcept : rt_(rt) {
        if (rt_) {
            rt_->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            pushed_ = true;
        }
    }
    ~ScopedAxisClip() noexcept {
        if (pushed_ && rt_) {
            rt_->PopAxisAlignedClip();
        }
    }

    ScopedAxisClip(const ScopedAxisClip&) = delete;
    ScopedAxisClip& operator=(const ScopedAxisClip&) = delete;

private:
    ID2D1RenderTarget* rt_ = nullptr;
    bool pushed_ = false;
};

// Scoped clipped PushLayer helper ensuring Grayscale text antialiasing (zero ClearType jump!)
class ScopedRoundedClip {
public:
    ScopedRoundedClip(ID2D1Factory* factory, ID2D1RenderTarget* rt, const D2D1_ROUNDED_RECT& rrect);
    ~ScopedRoundedClip();

    ScopedRoundedClip(const ScopedRoundedClip&) = delete;
    ScopedRoundedClip& operator=(const ScopedRoundedClip&) = delete;

private:
    ID2D1RenderTarget* rt_ = nullptr;
    ComPtr<ID2D1RoundedRectangleGeometry> geom_;
    ComPtr<ID2D1Layer> layer_;
    D2D1_TEXT_ANTIALIAS_MODE prevTextMode_ = D2D1_TEXT_ANTIALIAS_MODE_DEFAULT;
    bool pushed_ = false;
};

// Reusable pure Direct2D text input widget (eliminates Win32 EDIT ClearType/DPI jumping)
struct D2DTextBox {
    std::wstring text;
    std::wstring placeholder;
    D2D1_RECT_F bounds = {};
    bool focused = false;
    bool selectAll = false;
    size_t caretPos = 0;
    size_t maxLength = 128;

    bool HitTest(float x, float y) const noexcept {
        return x >= bounds.left && x <= bounds.right && y >= bounds.top && y <= bounds.bottom;
    }

    bool HandleChar(wchar_t ch);
    bool HandleKeyDown(WPARAM vk, HWND ownerHwnd);
    void Draw(ID2D1RenderTarget* rt, D2DEngine& engine, float scale, bool caretVisible) const;
};

// Drawing Primitives
void DrawVeilEmblem(ID2D1RenderTarget* rt, D2DEngine& engine, D2D1_RECT_F rect, float strokeScale = 1.0f);

void DrawVeilSurface(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    const StyleSettings& style,
    const std::wstring& badgeText,
    float scale,
    float opacityMultiplier = 1.0f,
    bool clickThroughBadge = false,
    const std::wstring& clickThroughText = L"",
    bool showResizeHandles = false);

void DrawGlassCard(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    float radius,
    uint32_t fillArgb = palette::kBgCard,
    uint32_t borderArgb = palette::kBorderSubtle,
    float borderWidth = 1.0f);

void DrawPillButton(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    const std::wstring& label,
    float scale,
    bool hovered,
    bool active,
    uint32_t accentArgb = palette::kAccentBlue,
    bool filledPrimary = false,
    float fontDip = 12.0f,
    float hoverBlend = -1.0f);

void DrawToggleSwitch(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    bool on,
    bool hovered,
    uint32_t activeArgb = palette::kAccentBlue,
    float animPos = -1.0f);

void DrawSliderBar(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    float normValue,
    bool hovered,
    uint32_t accentArgb = palette::kAccentBlue);

} // namespace veil
