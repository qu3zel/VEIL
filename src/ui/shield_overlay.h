#pragma once

#include "core/common.h"
#include "core/desktop_ops.h"
#include "core/i18n.h"
#include "core/manifest.h"
#include "core/window_tracker.h"
#include "ui/d2d_renderer.h"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace veil {

struct ShieldSummary {
    HWND targetHwnd = nullptr;
    std::wstring title;
    std::wstring processName;
    bool autoApplied = false;
};

struct RegionSummary {
    std::string id;
    std::string name;
    RECT bounds = {};
    bool clickThrough = false;
    VeilStyle style = VeilStyle::ObsidianVeil;
};

class OverlayManager {
public:
    using StateChangedCallback = std::function<void()>;
    using RegionCreatedCallback = std::function<void(const PinnedRegion&)>;
    using WindowPickedCallback = std::function<void(HWND)>;

    explicit OverlayManager(D2DEngine& engine);
    ~OverlayManager();

    OverlayManager(const OverlayManager&) = delete;
    OverlayManager& operator=(const OverlayManager&) = delete;

    void Initialize(HINSTANCE hInst, Lang lang, const StyleSettings& defaultStyle);
    void Shutdown();

    void SetLanguage(Lang lang);
    void SetDefaultStyle(const StyleSettings& style);
    void SetOnStateChanged(StateChangedCallback cb) { onStateChanged_ = std::move(cb); }

    // Window Shields (WDA_NONE — visible in OBS/Discord/Zoom capture)
    bool AddWindowShield(HWND targetHwnd, const StyleSettings* overrideStyle = nullptr, bool autoApplied = false);
    bool RemoveWindowShield(HWND targetHwnd);
    bool IsWindowShielded(HWND targetHwnd) const;
    void ClearAllWindowShields();
    void ClearAutoRuleShields();
    void SyncAutoRules(const VeilProfile& profile, bool autoApplyEnabled);
    void OnWindowEvent(const WindowEvent& ev, const VeilProfile& profile, bool autoApplyEnabled);
    std::vector<ShieldSummary> GetActiveShields() const;
    HWND GetWindowShieldHwnd(HWND targetHwnd) const; // For verification/testing

    // Region Veils (WDA_NONE — visible in capture, draggable/resizable, click-through + peek)
    std::string AddRegionVeil(const PinnedRegion& region);
    bool RemoveRegionVeil(const std::string& id);
    bool SetRegionClickThrough(const std::string& id, bool clickThrough);
    bool CycleRegionStyle(const std::string& id);
    void ClearAllRegionVeils();
    void LoadProfileRegions(const VeilProfile& profile);
    void SyncRegionsToProfile(VeilProfile& profile) const;
    std::vector<RegionSummary> GetActiveRegions() const;
    HWND GetRegionVeilHwnd(const std::string& id) const; // For verification/testing

    // Hold-to-Peek (temporarily reveals veiled area while held)
    void SetPeekActive(bool active);
    bool IsPeekActive() const noexcept { return peekActive_; }

    // Full-screen Multi-Monitor Animated Panic Veil (WDA_NONE — visible in capture)
    void TogglePanicVeil();
    void SetPanicVeil(bool active);
    bool IsPanicActive() const noexcept { return panicActive_; }

    // Interactive Region Snip & Crosshair Window Picker (WDA_EXCLUDEFROMCAPTURE — hidden from stream!)
    void StartRegionSnip(RegionCreatedCallback onComplete);
    void CancelRegionSnip();
    bool IsRegionSnipActive() const noexcept { return snipHwnd_ != nullptr; }

    void StartWindowPicker(WindowPickedCallback onPicked);
    void CancelWindowPicker();
    bool IsWindowPickerActive() const noexcept { return pickerHwnd_ != nullptr; }

    void ClearAllOverlays();
    int TotalActiveCount() const noexcept;

    bool IsAnimating() const noexcept;
    void TickFrame(float dtSec);

private:
    struct ShieldWindow {
        HWND targetHwnd = nullptr;
        HWND overlayHwnd = nullptr;
        LayeredSurface surface;
        StyleSettings style;
        bool useCustomStyle = false;
        bool autoApplied = false;
        bool dirtyRender = true;
        int renderedW = 0;
        int renderedH = 0;
        UINT renderedDpi = 0;
        float fadeAlpha = 0.15f;
        std::wstring title;
        std::wstring processName;
        RECT lastBounds = {};
    };

    struct RegionWindow {
        PinnedRegion data;
        HWND hwnd = nullptr;
        LayeredSurface surface;
        float fadeAlpha = 0.15f;
        bool hovered = false;
        bool dragging = false;
        int resizeEdge = 0; // bitmask: 1=L, 2=R, 4=T, 8=B
        POINT dragStartScreen = {};
        RECT dragStartRect = {};
    };

    struct PanicMonitorWindow {
        HWND hwnd = nullptr;
        LayeredSurface surface;
        RECT bounds = {};
        UINT dpi = 96;
        bool rendered = false;
    };

    void RegisterOverlayClasses();
    void EnsureOverlayAnimRunning() noexcept;
    void StepOverlayAnimations(float dtSec);
    BYTE ComputeOverlayAlpha(float fadeAlpha) const noexcept;
    void RenderShield(ShieldWindow& sw);
    void SyncShieldPlacement(ShieldWindow& sw);
    void RenderRegion(RegionWindow& rw);
    void RenderPanicAll(bool forceRedraw = false);
    void StepPanicAnimation();
    void RenderSnipOverlay();
    void RenderPickerOverlay();
    void NotifyChanged();

    static LRESULT CALLBACK ShieldWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK RegionWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK PanicWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK SnipWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK PickerWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    LRESULT HandleRegionMsg(RegionWindow& rw, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleSnipMsg(UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandlePickerMsg(UINT msg, WPARAM wp, LPARAM lp);

    D2DEngine& engine_;
    HINSTANCE hInst_ = nullptr;
    Lang lang_ = Lang::TR;
    StyleSettings defaultStyle_;
    bool classesRegistered_ = false;
    bool peekActive_ = false;
    float peekMul_ = 1.0f;
    float targetPeekMul_ = 1.0f;
    bool overlayAnimRunning_ = false;
    StateChangedCallback onStateChanged_;

    std::unordered_map<HWND, std::unique_ptr<ShieldWindow>> shields_;
    std::vector<std::unique_ptr<RegionWindow>> regions_;
    int nextRegionSeq_ = 1;

    // Panic Veil state
    bool panicActive_ = false;
    bool panicAnimatingOut_ = false;
    float panicProgress_ = 0.0f;
    float panicStartProgress_ = 0.0f;
    LARGE_INTEGER panicAnimStart_ = {};
    LARGE_INTEGER perfFreq_ = {};
    std::vector<std::unique_ptr<PanicMonitorWindow>> panicWindows_;

    // Region Snip state
    HWND snipHwnd_ = nullptr;
    LayeredSurface snipSurface_;
    RECT snipVirtualRect_ = {};
    RECT snipPrimaryRect_ = {};
    bool snipDragging_ = false;
    POINT snipStart_ = {};
    POINT snipCurr_ = {};
    RegionCreatedCallback onSnipComplete_;

    // Window Picker state
    HWND pickerHwnd_ = nullptr;
    LayeredSurface pickerSurface_;
    RECT pickerVirtualRect_ = {};
    RECT pickerPrimaryRect_ = {};
    HWND pickerHoverTarget_ = nullptr;
    RECT pickerHoverRect_ = {};
    bool pickerAnimInit_ = false;
    float pickerAnimL_ = 0.0f;
    float pickerAnimT_ = 0.0f;
    float pickerAnimR_ = 0.0f;
    float pickerAnimB_ = 0.0f;
    std::wstring pickerHoverLabel_;
    WindowPickedCallback onWindowPicked_;
};

} // namespace veil
