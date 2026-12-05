#pragma once

#include "core/common.h"
#include "core/desktop_ops.h"
#include "core/i18n.h"
#include "core/manifest.h"
#include "core/window_tracker.h"
#include "ui/d2d_renderer.h"
#include "ui/floating_pill.h"
#include "ui/shield_overlay.h"
#include "ui/tray_icon.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace veil {

enum class StudioTab {
    LiveShields = 0,
    RulesProfiles = 1,
    Appearance = 2,
    ShortcutsPresent = 3
};

class MainWindow {
public:
    MainWindow(
        D2DEngine& engine,
        VeilConfig& config,
        OverlayManager& overlays,
        WindowTracker& tracker,
        HotkeyManager& hotkeys,
        FloatingPill& pill,
        TrayIcon& tray);
    ~MainWindow() { Destroy(); }

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool Create(HINSTANCE hInst, bool startMinimized, bool recoveredIconsNotice = false);
    void Destroy();

    HWND Handle() const noexcept { return hwnd_; }
    void ShowAndFocus();
    void HideToTray();
    void RequestQuit();

    void SetActiveTab(StudioTab tab);
    StudioTab ActiveTab() const noexcept { return activeTab_; }
    void SetPersistEnabled(bool enabled) noexcept { persistEnabled_ = enabled; }
    void RefreshOpenWindows();
    void ApplyProfileChange(const std::string& profileId);
    void ToggleDesktopIconsPresentation();
    void ToggleFloatingPill();
    void StartSpotlightTour();

    bool IsAnimating() const noexcept;
    void TickFrame(float dtSec);

    // Renders a Classic Modern showcase poster with live Direct2D Studio UI (for docs/preview.png)
    bool RenderPreviewToPng(const std::wstring& pngPath, int width = 1440, int height = 900);

private:
    struct ClickItem {
        D2D1_RECT_F rect = {};
        int action = 0;
        int index = -1;
        std::string strArg;
        HWND hwndArg = nullptr;
        uint64_t animKey = 0;
    };

    struct AnimTrack {
        float val = 0.0f;
        float target = 0.0f;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMsg(UINT msg, WPARAM wp, LPARAM lp);

    void Paint();
    void RenderScene(ID2D1RenderTarget* rt, float fw, float fh, float s);
    void RenderTopBar(ID2D1RenderTarget* rt, float fw, float s);
    void RenderSidebar(ID2D1RenderTarget* rt, float fh, float s);
    void RenderTabLiveShields(ID2D1RenderTarget* rt, D2D1_RECT_F area, float s);
    void RenderTabRulesProfiles(ID2D1RenderTarget* rt, D2D1_RECT_F area, float s);
    void RenderTabAppearance(ID2D1RenderTarget* rt, D2D1_RECT_F area, float s);
    void RenderTabShortcuts(ID2D1RenderTarget* rt, D2D1_RECT_F area, float s);
    void RenderSpotlightTour(ID2D1RenderTarget* rt, float fw, float fh, float s);

    void HandleClick(float x, float y);
    void UpdateHover(float x, float y);
    void HandleSliderDrag(float x);
    void HandleHotkeyRecord(WPARAM vk);
    void EnsureUiAnimRunning() noexcept;
    float TrackHoverAnim(uint64_t key, bool hovered);
    float TrackToggleAnim(uint64_t key, bool on);
    static uint64_t MakeItemKey(int action, int index, const std::string& strArg = {}, HWND hwndArg = nullptr) noexcept;
    void SyncLanguageAndScale();
    void SyncTrayTooltip();
    void PersistConfig();
    Lang CurrentLang() const noexcept { return ResolveLanguage(config_.language); }
    float CurrentScale() const noexcept { return EffectiveScale(dpi_, config_.uiScalePercent); }

    D2DEngine& engine_;
    VeilConfig& config_;
    OverlayManager& overlays_;
    WindowTracker& tracker_;
    HotkeyManager& hotkeys_;
    FloatingPill& pill_;
    TrayIcon& tray_;

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    UINT msgTaskbarCreated_ = 0;
    UINT msgActivateExisting_ = 0;
    HwndCanvas canvas_;

    StudioTab activeTab_ = StudioTab::LiveShields;
    std::vector<WindowInfo> openWindows_;
    float scrollOffsetY_ = 0.0f;
    float targetScrollY_ = 0.0f;
    float maxScrollY_ = 0.0f;
    float rulesScrollY_ = 0.0f;
    float targetRulesScrollY_ = 0.0f;
    float maxRulesScrollY_ = 0.0f;
    float regionsScrollY_ = 0.0f;
    float targetRegionsScrollY_ = 0.0f;
    float maxRegionsScrollY_ = 0.0f;
    D2D1_RECT_F rcWinListArea_ = {};
    D2D1_RECT_F rcRegListArea_ = {};
    D2D1_RECT_F rcRuleListArea_ = {};
    D2D1_RECT_F rcToastClose_ = {};
    bool mouseTracked_ = false;

    // Subtle fluid animations
    bool uiAnimRunning_ = false;
    bool animRequestedDuringPaint_ = false;
    bool sliderOverlayDirty_ = false;
    float animTabSlot_ = 0.0f;
    float animTabAlpha_ = 1.0f;
    float animTabSlideDip_ = 0.0f;
    std::unordered_map<uint64_t, AnimTrack> hoverAnims_;
    std::unordered_map<uint64_t, AnimTrack> toggleAnims_;
    uint64_t hoveredAnimKey_ = 0;

    // Spotlight tour smooth position interpolation
    bool tourPosInit_ = false;
    float pendingTourDt_ = 0.0f;
    float tourPulseRad_ = 0.0f;
    float tourDashOffset_ = 0.0f;
    float animTourCx_ = 0.0f;
    float animTourCy_ = 0.0f;
    float animTourRx_ = 60.0f;
    float animTourRy_ = 36.0f;
    float animTourCardX_ = 0.0f;
    float animTourCardY_ = 0.0f;

    // Interactive widget state
    std::vector<ClickItem> clickItems_;
    int hoverItemIdx_ = -1;
    D2D1_RECT_F rcOpacitySlider_ = {};
    D2D1_RECT_F rcRadiusSlider_ = {};
    int activeSliderDrag_ = 0; // 1=Opacity, 2=Radius
    D2DTextBox customLabelBox_;
    bool caretVisible_ = true;

    // Hotkey live recorder (0=none, 1..5 = HotkeyId)
    int recordingHotkeySlot_ = 0;

    // Spotlight Guided Tour state
    bool tourActive_ = false;
    int tourStep_ = 0; // 0..4
    D2D1_RECT_F tourTargetRects_[5] = {};
    D2D1_RECT_F rcTourPrev_ = {};
    D2D1_RECT_F rcTourNext_ = {};
    D2D1_RECT_F rcTourSkip_ = {};
    int hoverTourBtn_ = 0;
    float tourBtnHover_[3] = {};

    // Status banner (e.g. crash icon recovery notice)
    std::wstring statusNotice_;
    bool persistEnabled_ = true;
    bool quitting_ = false;
};

} // namespace veil
