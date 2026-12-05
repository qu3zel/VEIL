#pragma once

#include "core/common.h"
#include "core/desktop_ops.h"
#include "core/i18n.h"
#include "ui/d2d_renderer.h"

#include <functional>

namespace veil {

struct FloatingPillCallbacks {
    std::function<void()> onOpenStudio;
    std::function<void()> onTogglePanic;
    std::function<void()> onTogglePresentation;
    std::function<void()> onStartRegionSnip;
    std::function<void()> onStartWindowPicker;
    std::function<void(int x, int y)> onPositionChanged;
};

class FloatingPill {
public:
    explicit FloatingPill(D2DEngine& engine);
    ~FloatingPill() { Destroy(); }

    FloatingPill(const FloatingPill&) = delete;
    FloatingPill& operator=(const FloatingPill&) = delete;

    bool Create(
        HINSTANCE hInst,
        Lang lang,
        int uiScalePercent,
        bool excludeFromCapture,
        int savedX,
        int savedY,
        FloatingPillCallbacks callbacks);
    void Destroy();

    void SetVisible(bool visible);
    bool IsVisible() const noexcept;
    HWND Handle() const noexcept { return hwnd_; }

    void SetLanguage(Lang lang);
    void SetUiScale(int uiScalePercent);
    void SetCaptureExcluded(bool exclude);
    void UpdateStatus(int activeShieldCount, bool panicActive, bool desktopIconsHidden);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMsg(UINT msg, WPARAM wp, LPARAM lp);
    void ComputeDimensions(int& outW, int& outH) const;
    void Render();
    int HitTestButton(float x, float y) const;
    void EnsureAnimRunning();
    void StepAnim();

    D2DEngine& engine_;
    LayeredSurface surface_;
    HWND hwnd_ = nullptr;
    Lang lang_ = Lang::TR;
    int uiScalePercent_ = 100;
    UINT dpi_ = 96;
    bool excludeFromCapture_ = true;

    int posX_ = 40;
    int posY_ = 40;
    int activeShields_ = 0;
    bool panicActive_ = false;
    bool presentationActive_ = false;

    int hoverBtn_ = 0; // 1=StudioBadge, 2=Panic, 3=Present, 4=Region, 5=Pick
    float btnHover_[5] = {};
    float panicAnim_ = 0.0f;
    float presentAnim_ = 0.0f;
    bool animRunning_ = false;
    LARGE_INTEGER lastTick_ = {};
    LARGE_INTEGER perfFreq_ = {};
    bool dragging_ = false;
    bool movedDuringDrag_ = false;
    POINT dragStartCursor_ = {};
    POINT dragStartPos_ = {};

    D2D1_RECT_F rcBadge_ = {};
    D2D1_RECT_F rcPanic_ = {};
    D2D1_RECT_F rcPresent_ = {};
    D2D1_RECT_F rcRegion_ = {};
    D2D1_RECT_F rcPick_ = {};

    FloatingPillCallbacks cb_;
};

} // namespace veil
