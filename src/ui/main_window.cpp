#include "ui/main_window.h"
#include "ui/themed_dialogs.h"

#include <cmath>
#include <cstdio>

namespace veil {

namespace {

constexpr const wchar_t* kClsMainWindow = L"VEIL_StudioMainWindow";
constexpr UINT_PTR kTimerCaret          = 101;
constexpr UINT_PTR kTimerPeekPoll       = 103;

enum ClickAction {
    kActNone = 0,
    kActLangAuto,
    kActLangTr,
    kActLangEn,
    kActScaleDown,
    kActScaleReset,
    kActScaleUp,
    kActStartTour,
    kActWinMin,
    kActWinMax,
    kActWinClose,
    kActSelectTab,
    // Live Shields tab
    kActPickWindow,
    kActDrawRegion,
    kActTogglePanic,
    kActClearAll,
    kActRefreshWindows,
    kActToggleWindowShield,
    kActToggleRegionClickThrough,
    kActCycleRegionStyle,
    kActDeleteRegion,
    // Rules & Profiles tab
    kActSelectProfile,
    kActToggleAutoApply,
    kActAddRule,
    kActToggleRuleEnabled,
    kActEditRule,
    kActDeleteRule,
    // Appearance tab
    kActSelectStyle,
    kActPickPrimaryColor,
    kActPickAccentColor,
    kActToggleShowBadge,
    // Shortcuts & Presentation tab
    kActRecordHotkey,
    kActResetHotkeys,
    kActToggleDesktopIcons,
    kActToggleFloatingPill,
    kActToggleExcludeCapture,
    kActToggleStartMinimized,
    kActDismissToast
};

bool PtInRectF(D2D1_RECT_F r, float x, float y) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

StrId StyleNameId(VeilStyle st) noexcept {
    switch (st) {
        case VeilStyle::FrostedAcrylic:    return StrId::StyleFrosted;
        case VeilStyle::ObsidianVeil:      return StrId::StyleObsidian;
        case VeilStyle::DiagonalHatchGrid: return StrId::StyleHatch;
        case VeilStyle::MinimalSolid:      return StrId::StyleMinimal;
    }
    return StrId::StyleObsidian;
}

} // namespace

MainWindow::MainWindow(
    D2DEngine& engine,
    VeilConfig& config,
    OverlayManager& overlays,
    WindowTracker& tracker,
    HotkeyManager& hotkeys,
    FloatingPill& pill,
    TrayIcon& tray)
    : engine_(engine),
      config_(config),
      overlays_(overlays),
      tracker_(tracker),
      hotkeys_(hotkeys),
      pill_(pill),
      tray_(tray) {}

bool MainWindow::Create(HINSTANCE hInst, bool startMinimized, bool recoveredIconsNotice) {
    hInst_ = hInst;
    msgTaskbarCreated_ = ::RegisterWindowMessageW(L"TaskbarCreated");
    msgActivateExisting_ = ::RegisterWindowMessageW(L"VEIL_ActivateExistingInstance");

    WNDCLASSEXW wc = {};
    if (!::GetClassInfoExW(hInst_, kClsMainWindow, &wc)) {
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hInst_;
        wc.hIcon = static_cast<HICON>(::LoadImageW(hInst_, MAKEINTRESOURCEW(kIconResId), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
        wc.hIconSm = static_cast<HICON>(::LoadImageW(hInst_, MAKEINTRESOURCEW(kIconResId), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
        wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClsMainWindow;
        ::RegisterClassExW(&wc);
    }

    dpi_ = GetSystemDpiSafe();
    float s = CurrentScale();
    int w = static_cast<int>(std::lround(1020.0f * s));
    int h = static_cast<int>(std::lround(680.0f * s));

    auto monitors = EnumerateMonitors();
    RECT work = monitors.front().workArea;
    for (const auto& m : monitors) {
        if (m.isPrimary) {
            work = m.workArea;
            dpi_ = m.dpi;
            break;
        }
    }
    s = CurrentScale();
    w = std::min(static_cast<int>(work.right - work.left) - 40, static_cast<int>(std::lround(1020.0f * s)));
    h = std::min(static_cast<int>(work.bottom - work.top) - 40, static_cast<int>(std::lround(680.0f * s)));
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    hwnd_ = ::CreateWindowExW(
        WS_EX_APPWINDOW,
        kClsMainWindow,
        L"VEIL",
        WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
        x, y, w, h,
        nullptr, nullptr, hInst_, this);
    if (!hwnd_) return false;

    ApplyDwmFramelessStyle(hwnd_, true, RGB(48, 66, 98));
    SetWindowCaptureExclusion(hwnd_, config_.excludeFromCapture);

    customLabelBox_.text = Utf8ToWide(config_.ActiveProfile().style.customLabel);
    customLabelBox_.maxLength = 42;
    if (recoveredIconsNotice) {
        statusNotice_ = Tr(CurrentLang(), StrId::RecoveredDesktopNotice);
    }

    // Wire subsystems
    hotkeys_.AttachWindow(hwnd_);
    hotkeys_.ApplyConfig(config_.hotkeys);

    overlays_.Initialize(hInst_, CurrentLang(), config_.ActiveProfile().style);
    overlays_.SetOnStateChanged([this]() {
        pill_.UpdateStatus(overlays_.TotalActiveCount(), overlays_.IsPanicActive(), config_.desktopIconsHidden);
        SyncTrayTooltip();
        if (hwnd_ && ::IsWindow(hwnd_)) ::InvalidateRect(hwnd_, nullptr, FALSE);
    });
    overlays_.LoadProfileRegions(config_.ActiveProfile());

    tracker_.StartHooks([this](const WindowEvent& ev) {
        overlays_.OnWindowEvent(ev, config_.ActiveProfile(), config_.autoApplyRules);
    });
    overlays_.SyncAutoRules(config_.ActiveProfile(), config_.autoApplyRules);

    FloatingPillCallbacks pillCb;
    pillCb.onOpenStudio = [this]() { ShowAndFocus(); };
    pillCb.onTogglePanic = [this]() { overlays_.TogglePanicVeil(); };
    pillCb.onTogglePresentation = [this]() { ToggleDesktopIconsPresentation(); };
    pillCb.onStartRegionSnip = [this]() {
        overlays_.StartRegionSnip([this](const PinnedRegion&) {
            overlays_.SyncRegionsToProfile(config_.ActiveProfile());
            PersistConfig();
            if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
        });
    };
    pillCb.onStartWindowPicker = [this]() {
        overlays_.StartWindowPicker([this](HWND) {
            RefreshOpenWindows();
            if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
        });
    };
    pillCb.onPositionChanged = [this](int px, int py) {
        config_.floatingPillX = px;
        config_.floatingPillY = py;
        PersistConfig();
    };
    pill_.Create(hInst_, CurrentLang(), config_.uiScalePercent, config_.excludeFromCapture,
                 config_.floatingPillX, config_.floatingPillY, std::move(pillCb));
    pill_.UpdateStatus(overlays_.TotalActiveCount(), overlays_.IsPanicActive(), config_.desktopIconsHidden);
    pill_.SetVisible(config_.floatingPillVisible);

    TrayCallbacks trayCb;
    trayCb.onOpenStudio = [this]() { ShowAndFocus(); };
    trayCb.onTogglePanic = [this]() { overlays_.TogglePanicVeil(); };
    trayCb.onStartRegionSnip = [this]() {
        overlays_.StartRegionSnip([this](const PinnedRegion&) {
            overlays_.SyncRegionsToProfile(config_.ActiveProfile());
            PersistConfig();
        });
    };
    trayCb.onStartWindowPicker = [this]() {
        overlays_.StartWindowPicker([this](HWND) { RefreshOpenWindows(); });
    };
    trayCb.onTogglePresentation = [this]() { ToggleDesktopIconsPresentation(); };
    trayCb.onToggleFloatingPill = [this]() { ToggleFloatingPill(); };
    trayCb.onSelectProfile = [this](const std::string& pid) { ApplyProfileChange(pid); };
    trayCb.onQuit = [this]() { RequestQuit(); };
    tray_.Create(hwnd_, hInst_, std::move(trayCb));
    SyncTrayTooltip();

    RefreshOpenWindows();

    ::SetTimer(hwnd_, kTimerCaret, 530, nullptr);
    ::SetTimer(hwnd_, kTimerPeekPoll, 45, nullptr);

    if (!startMinimized && !config_.startMinimized) {
        ::ShowWindow(hwnd_, SW_SHOW);
        ::UpdateWindow(hwnd_);
        if (!config_.tourCompleted) {
            StartSpotlightTour();
        }
    }

    return true;
}

void MainWindow::Destroy() {
    if (hwnd_) {
        ::KillTimer(hwnd_, kTimerCaret);
        ::KillTimer(hwnd_, kTimerPeekPoll);
        uiAnimRunning_ = false;
        hotkeys_.UnregisterAll();
        tracker_.StopHooks();
        tray_.Remove();
        pill_.Destroy();
        overlays_.Shutdown();
        canvas_.Release();
        if (::IsWindow(hwnd_)) {
            ::DestroyWindow(hwnd_);
        }
        hwnd_ = nullptr;
    }
}

void MainWindow::ShowAndFocus() {
    if (!hwnd_ || !::IsWindow(hwnd_)) return;
    if (::IsIconic(hwnd_)) ::ShowWindow(hwnd_, SW_RESTORE);
    else ::ShowWindow(hwnd_, SW_SHOW);
    ::SetForegroundWindow(hwnd_);
    RefreshOpenWindows();
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::HideToTray() {
    if (hwnd_ && ::IsWindow(hwnd_)) {
        ::ShowWindow(hwnd_, SW_HIDE);
    }
}

void MainWindow::RequestQuit() {
    quitting_ = true;
    if (config_.desktopIconsHidden) {
        SetDesktopIconsHidden(false, config_);
    }
    overlays_.SyncRegionsToProfile(config_.ActiveProfile());
    PersistConfig();
    if (hwnd_ && ::IsWindow(hwnd_)) {
        ::DestroyWindow(hwnd_);
    }
}

uint64_t MainWindow::MakeItemKey(int action, int index, const std::string& strArg, HWND hwndArg) noexcept {
    uint64_t h = static_cast<uint64_t>(action) * 0x9E3779B97F4A7C15ULL;
    h ^= static_cast<uint64_t>(static_cast<uint32_t>(index + 1)) * 0xBF58476D1CE4E5B9ULL;
    h ^= reinterpret_cast<uintptr_t>(hwndArg) * 0x94D049BB133111EBULL;
    for (unsigned char c : strArg) {
        h = (h ^ c) * 0x100000001B3ULL;
    }
    return h;
}

float MainWindow::TrackHoverAnim(uint64_t key, bool hovered) {
    float target = hovered ? 1.0f : 0.0f;
    auto it = hoverAnims_.find(key);
    if (it == hoverAnims_.end()) {
        if (hovered) {
            hoverAnims_[key] = {0.0f, 1.0f};
            EnsureUiAnimRunning();
        }
        return 0.0f;
    }
    if (it->second.target != target) {
        it->second.target = target;
        EnsureUiAnimRunning();
    }
    return it->second.val;
}

float MainWindow::TrackToggleAnim(uint64_t key, bool on) {
    float target = on ? 1.0f : 0.0f;
    auto it = toggleAnims_.find(key);
    if (it == toggleAnims_.end()) {
        toggleAnims_[key] = {target, target};
        return target;
    }
    if (it->second.target != target) {
        it->second.target = target;
        EnsureUiAnimRunning();
    }
    return it->second.val;
}

bool MainWindow::IsAnimating() const noexcept {
    if (!hwnd_ || !::IsWindow(hwnd_) || !::IsWindowVisible(hwnd_) || ::IsIconic(hwnd_)) {
        return false;
    }
    return uiAnimRunning_ || tourActive_ || sliderOverlayDirty_;
}

void MainWindow::EnsureUiAnimRunning() noexcept {
    if (hwnd_ && ::IsWindow(hwnd_)) {
        uiAnimRunning_ = true;
        animRequestedDuringPaint_ = true;
    }
}

void MainWindow::TickFrame(float dtSec) {
    if (!hwnd_ || !::IsWindow(hwnd_)) {
        uiAnimRunning_ = false;
        sliderOverlayDirty_ = false;
        return;
    }
    if (!::IsWindowVisible(hwnd_) || ::IsIconic(hwnd_)) {
        if (sliderOverlayDirty_) {
            overlays_.SetDefaultStyle(config_.ActiveProfile().style);
            sliderOverlayDirty_ = false;
        }
        if (!tourActive_) {
            uiAnimRunning_ = false;
        }
        return;
    }

    float dt = std::clamp(dtSec, 0.0005f, 0.05f);
    bool any = false;

    if (sliderOverlayDirty_) {
        overlays_.SetDefaultStyle(config_.ActiveProfile().style);
        sliderOverlayDirty_ = false;
        any = true;
    }

    if (SmoothToward(animTabSlot_, static_cast<float>(activeTab_), dt, 20.0f, 0.004f)) any = true;
    if (SmoothToward(animTabAlpha_, 1.0f, dt, 18.0f, 0.004f)) any = true;
    if (SmoothToward(animTabSlideDip_, 0.0f, dt, 22.0f, 0.06f)) any = true;

    if (SmoothToward(scrollOffsetY_, std::clamp(targetScrollY_, 0.0f, maxScrollY_), dt, 20.0f, 0.2f)) any = true;
    if (SmoothToward(rulesScrollY_, std::clamp(targetRulesScrollY_, 0.0f, maxRulesScrollY_), dt, 20.0f, 0.2f)) any = true;
    if (SmoothToward(regionsScrollY_, std::clamp(targetRegionsScrollY_, 0.0f, maxRegionsScrollY_), dt, 20.0f, 0.2f)) any = true;

    for (auto it = hoverAnims_.begin(); it != hoverAnims_.end();) {
        if (SmoothToward(it->second.val, it->second.target, dt, 18.0f, 0.004f)) {
            any = true;
        }
        if (it->second.target <= 0.0f && it->second.val <= 0.004f) {
            it = hoverAnims_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto& kv : toggleAnims_) {
        if (SmoothToward(kv.second.val, kv.second.target, dt, 22.0f, 0.004f)) {
            any = true;
        }
    }

    if (tourActive_) {
        any = true;
        tourPulseRad_ += dt * 7.0f;
        if (tourPulseRad_ >= 6.2831853f) tourPulseRad_ -= 6.2831853f;
        tourDashOffset_ += dt * 17.5f;
        if (tourDashOffset_ >= 9.0f) tourDashOffset_ -= 9.0f;
        pendingTourDt_ = dt;
        for (int i = 0; i < 3; ++i) {
            SmoothToward(tourBtnHover_[i], (hoverTourBtn_ == (i + 1)) ? 1.0f : 0.0f, dt, 20.0f, 0.004f);
        }
    }

    // Paint directly on this VSync frame (avoids WM_PAINT starvation under high-Hz mice)
    animRequestedDuringPaint_ = false;
    Paint();
    ::ValidateRect(hwnd_, nullptr);

    if (!any && !animRequestedDuringPaint_) {
        uiAnimRunning_ = false;
    }
}

void MainWindow::SetActiveTab(StudioTab tab) {
    if (activeTab_ != tab) {
        animTabAlpha_ = 0.28f;
        animTabSlideDip_ = 8.0f;
        hoverAnims_.clear();
        hoverItemIdx_ = -1;
        hoveredAnimKey_ = 0;
        EnsureUiAnimRunning();
    }
    activeTab_ = tab;
    scrollOffsetY_ = 0.0f;
    targetScrollY_ = 0.0f;
    rulesScrollY_ = 0.0f;
    targetRulesScrollY_ = 0.0f;
    regionsScrollY_ = 0.0f;
    targetRegionsScrollY_ = 0.0f;
    recordingHotkeySlot_ = 0;
    if (tab == StudioTab::LiveShields) RefreshOpenWindows();
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::RefreshOpenWindows() {
    openWindows_ = WindowTracker::EnumerateTopLevelWindows();
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::ApplyProfileChange(const std::string& profileId) {
    overlays_.SyncRegionsToProfile(config_.ActiveProfile());
    if (!config_.SelectProfile(profileId)) return;

    const auto& prof = config_.ActiveProfile();
    customLabelBox_.text = Utf8ToWide(prof.style.customLabel);
    customLabelBox_.caretPos = customLabelBox_.text.size();

    overlays_.SetDefaultStyle(prof.style);
    overlays_.LoadProfileRegions(prof);
    overlays_.SyncAutoRules(prof, config_.autoApplyRules);

    if (prof.hideDesktopIcons != config_.desktopIconsHidden) {
        SetDesktopIconsHidden(prof.hideDesktopIcons, config_);
    }

    pill_.UpdateStatus(overlays_.TotalActiveCount(), overlays_.IsPanicActive(), config_.desktopIconsHidden);
    SyncTrayTooltip();
    PersistConfig();
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::ToggleDesktopIconsPresentation() {
    bool nextHidden = !config_.desktopIconsHidden;
    SetDesktopIconsHidden(nextHidden, config_);
    config_.ActiveProfile().hideDesktopIcons = nextHidden;
    pill_.UpdateStatus(overlays_.TotalActiveCount(), overlays_.IsPanicActive(), config_.desktopIconsHidden);
    SyncTrayTooltip();
    PersistConfig();
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::ToggleFloatingPill() {
    config_.floatingPillVisible = !config_.floatingPillVisible;
    pill_.SetVisible(config_.floatingPillVisible);
    PersistConfig();
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::StartSpotlightTour() {
    tourActive_ = true;
    tourStep_ = 0;
    tourPulseRad_ = 0.0f;
    tourDashOffset_ = 0.0f;
    pendingTourDt_ = 0.0f;
    tourPosInit_ = false;
    hoverTourBtn_ = 0;
    for (float& h : tourBtnHover_) h = 0.0f;
    if (activeTab_ != StudioTab::LiveShields) {
        SetActiveTab(StudioTab::LiveShields);
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::SyncLanguageAndScale() {
    Lang lang = CurrentLang();
    overlays_.SetLanguage(lang);
    pill_.SetLanguage(lang);
    pill_.SetUiScale(config_.uiScalePercent);
    SyncTrayTooltip();
    PersistConfig();
    if (hwnd_ && ::IsWindow(hwnd_)) {
        if (!::IsZoomed(hwnd_)) {
            RECT wr = {};
            ::GetWindowRect(hwnd_, &wr);
            float s = CurrentScale();
            int minW = static_cast<int>(std::lround(780.0f * s));
            int minH = static_cast<int>(std::lround(540.0f * s));
            int curW = static_cast<int>(wr.right - wr.left);
            int curH = static_cast<int>(wr.bottom - wr.top);
            if (curW < minW || curH < minH) {
                RECT desired = {wr.left, wr.top, wr.left + std::max(curW, minW), wr.top + std::max(curH, minH)};
                RECT cl = ClampRectToNearestMonitor(desired, true, 640, 480);
                ::SetWindowPos(hwnd_, nullptr, cl.left, cl.top, cl.right - cl.left, cl.bottom - cl.top,
                               SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::SyncTrayTooltip() {
    std::wstring tip = L"VEIL \u2014 " + std::to_wstring(overlays_.TotalActiveCount()) +
                       L" " + Tr(CurrentLang(), StrId::StatusProtected);
    tray_.UpdateTooltip(tip);
}

void MainWindow::PersistConfig() {
    if (!persistEnabled_) return;
    SaveConfig(config_);
}

// ============================================================================
// Offscreen Classic Modern Preview Showcase Renderer (docs/preview.png)
// ============================================================================

bool MainWindow::RenderPreviewToPng(const std::wstring& pngPath, int width, int height) {
    if (!engine_.IsReady()) return false;
    width = std::max(1200, width);
    height = std::max(760, height);

    const float fw = static_cast<float>(width);
    const float fh = static_cast<float>(height);
    const float ps = std::min(fw / 1440.0f, fh / 900.0f);

    // 1. Render authentic live English VEIL Studio window onto dedicated offscreen surface
    const int studioW = std::max(640, static_cast<int>(std::lround(988.0f * ps)));
    const int studioH = std::max(440, static_cast<int>(std::lround(636.0f * ps)));
    LayeredSurface studioSurf;
    if (!studioSurf.EnsureSize(engine_, studioW, studioH)) return false;

    const bool hadTour = tourActive_;
    const StudioTab prevTab = activeTab_;
    const float prevSlot = animTabSlot_;
    const float prevAlpha = animTabAlpha_;
    const float prevSlide = animTabSlideDip_;
    const std::string prevLang = config_.language;

    tourActive_ = false;
    activeTab_ = StudioTab::Appearance;
    animTabSlot_ = static_cast<float>(StudioTab::Appearance);
    animTabAlpha_ = 1.0f;
    animTabSlideDip_ = 0.0f;
    config_.language = "en";

    auto restoreState = MakeScopeExit([&]() {
        tourActive_ = hadTour;
        activeTab_ = prevTab;
        animTabSlot_ = prevSlot;
        animTabAlpha_ = prevAlpha;
        animTabSlideDip_ = prevSlide;
        config_.language = prevLang;
    });

    if (auto* srt = studioSurf.BeginDraw()) {
        RenderScene(srt, static_cast<float>(studioW), static_cast<float>(studioH), 0.95f * ps);
        if (!studioSurf.EndDrawOnly() || !studioSurf.PixelData()) return false;
    } else {
        return false;
    }

    // 2. Compose the Classic Modern architectural showcase poster
    LayeredSurface posterSurf;
    if (!posterSurf.EnsureSize(engine_, width, height)) return false;
    auto* rt = posterSurf.BeginDraw();
    if (!rt) return false;

    auto makeSerifFmt = [&](float px, DWRITE_FONT_WEIGHT w, DWRITE_TEXT_ALIGNMENT ha = DWRITE_TEXT_ALIGNMENT_LEADING) {
        ComPtr<IDWriteTextFormat> fmt;
        if (engine_.DWriteFactory()) {
            if (SUCCEEDED(engine_.DWriteFactory()->CreateTextFormat(
                    L"Georgia", nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                    std::max(8.0f, px), L"", fmt.Put())) && fmt) {
                fmt->SetTextAlignment(ha);
                fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            }
        }
        return fmt;
    };

    // Deep obsidian studio backdrop gradient
    {
        D2D1_GRADIENT_STOP bgStops[3] = {
            {0.0f, ArgbToD2D(0xFF06090F)},
            {0.52f, ArgbToD2D(0xFF0B111E)},
            {1.0f, ArgbToD2D(0xFF070A12)}
        };
        ComPtr<ID2D1GradientStopCollection> gsc;
        ComPtr<ID2D1LinearGradientBrush> grad;
        if (SUCCEEDED(rt->CreateGradientStopCollection(bgStops, 3, gsc.Put())) &&
            SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(fw, fh)),
                gsc.Get(), grad.Put()))) {
            rt->FillRectangle(D2D1::RectF(0, 0, fw, fh), grad.Get());
        }
    }

    // Subtle multi-source editorial ambient lighting (warm champagne + sapphire + violet)
    auto drawRadialGlow = [&](float cx, float cy, float rx, float ry, uint32_t centerArgb) {
        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, ArgbToD2D(centerArgb)},
            {1.0f, ArgbToD2D(centerArgb & 0x00FFFFFFu)}
        };
        ComPtr<ID2D1GradientStopCollection> gsc;
        ComPtr<ID2D1RadialGradientBrush> rgrad;
        if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, gsc.Put())) &&
            SUCCEEDED(rt->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rx, ry),
                gsc.Get(), rgrad.Put()))) {
            rt->FillRectangle(D2D1::RectF(0, 0, fw, fh), rgrad.Get());
        }
    };
    drawRadialGlow(fw * 0.14f, fh * 0.08f, fw * 0.36f, fh * 0.32f, 0x16E2C89C); // Warm classic champagne glow
    drawRadialGlow(fw * 0.44f, fh * 0.14f, fw * 0.45f, fh * 0.42f, 0x1C5EA8FF); // Sapphire top light
    drawRadialGlow(fw * 0.88f, fh * 0.86f, fw * 0.42f, fh * 0.44f, 0x1A8B5CF6); // Royal violet depth glow

    // Fine architectural drafting grid inside poster frame
    const float frameInset = 18.0f * ps;
    const D2D1_RECT_F outerFrame = D2D1::RectF(frameInset, frameInset, fw - frameInset, fh - frameInset);
    {
        ScopedAxisClip gridClip(rt, outerFrame);
        auto gridBr = engine_.GetSolidBrush(rt, 0x07FFFFFF);
        if (gridBr) {
            const float step = 48.0f * ps;
            for (float gx = outerFrame.left + step; gx < outerFrame.right; gx += step) {
                rt->DrawLine(D2D1::Point2F(gx, outerFrame.top), D2D1::Point2F(gx, outerFrame.bottom), gridBr.Get(), 1.0f);
            }
            for (float gy = outerFrame.top + step; gy < outerFrame.bottom; gy += step) {
                rt->DrawLine(D2D1::Point2F(outerFrame.left, gy), D2D1::Point2F(outerFrame.right, gy), gridBr.Get(), 1.0f);
            }
        }
    }

    // Classic Modern double-hairline frame + champagne corner registration brackets
    {
        auto rimOuter = engine_.GetSolidBrush(rt, 0x1EFFFFFF);
        auto rimInner = engine_.GetSolidBrush(rt, 0x0BFFFFFF);
        auto goldBr = engine_.GetSolidBrush(rt, 0x8CD4BA8A);
        if (rimOuter) rt->DrawRectangle(outerFrame, rimOuter.Get(), 1.0f);
        D2D1_RECT_F innerFrame = D2D1::RectF(frameInset + 5.0f * ps, frameInset + 5.0f * ps,
                                             fw - frameInset - 5.0f * ps, fh - frameInset - 5.0f * ps);
        if (rimInner) rt->DrawRectangle(innerFrame, rimInner.Get(), 1.0f);
        if (goldBr) {
            const float tk = 16.0f * ps;
            const float sw = 1.6f * ps;
            // TL
            rt->DrawLine(D2D1::Point2F(outerFrame.left, outerFrame.top), D2D1::Point2F(outerFrame.left + tk, outerFrame.top), goldBr.Get(), sw);
            rt->DrawLine(D2D1::Point2F(outerFrame.left, outerFrame.top), D2D1::Point2F(outerFrame.left, outerFrame.top + tk), goldBr.Get(), sw);
            // TR
            rt->DrawLine(D2D1::Point2F(outerFrame.right, outerFrame.top), D2D1::Point2F(outerFrame.right - tk, outerFrame.top), goldBr.Get(), sw);
            rt->DrawLine(D2D1::Point2F(outerFrame.right, outerFrame.top), D2D1::Point2F(outerFrame.right, outerFrame.top + tk), goldBr.Get(), sw);
            // BL
            rt->DrawLine(D2D1::Point2F(outerFrame.left, outerFrame.bottom), D2D1::Point2F(outerFrame.left + tk, outerFrame.bottom), goldBr.Get(), sw);
            rt->DrawLine(D2D1::Point2F(outerFrame.left, outerFrame.bottom), D2D1::Point2F(outerFrame.left, outerFrame.bottom - tk), goldBr.Get(), sw);
            // BR
            rt->DrawLine(D2D1::Point2F(outerFrame.right, outerFrame.bottom), D2D1::Point2F(outerFrame.right - tk, outerFrame.bottom), goldBr.Get(), sw);
            rt->DrawLine(D2D1::Point2F(outerFrame.right, outerFrame.bottom), D2D1::Point2F(outerFrame.right, outerFrame.bottom - tk), goldBr.Get(), sw);
        }
    }

    const float padX = 52.0f * ps;
    const uint32_t kChampagne = 0xFFD8C29B;

    auto goldBr   = engine_.GetSolidBrush(rt, kChampagne);
    auto txtPriBr = engine_.GetSolidBrush(rt, 0xFFF5F7FC);
    auto txtSecBr = engine_.GetSolidBrush(rt, 0xFFB7C4DA);
    auto txtMutBr = engine_.GetSolidBrush(rt, 0xFF7B8BA6);
    auto hairBr   = engine_.GetSolidBrush(rt, 0x22FFFFFF);

    // 3. Top Editorial Header
    {
        auto eyebrowFmt = engine_.CreateTextFormat(10.0f * ps, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        auto wordmarkFmt = makeSerifFmt(33.0f * ps, DWRITE_FONT_WEIGHT_BOLD);
        auto taglineFmt = engine_.CreateTextFormat(18.0f * ps, DWRITE_FONT_WEIGHT_LIGHT);
        auto subCapFmt = engine_.CreateTextFormat(11.5f * ps, DWRITE_FONT_WEIGHT_REGULAR);

        const std::wstring eyebrow = L"N A T I V E   W I N D O W S   P R I V A C Y   S T U D I O   \u00B7   v 1 . 0";
        if (eyebrowFmt && goldBr) {
            rt->DrawTextW(eyebrow.c_str(), static_cast<UINT32>(eyebrow.size()), eyebrowFmt.Get(),
                          D2D1::RectF(padX, 34.0f * ps, fw * 0.65f, 52.0f * ps), goldBr.Get());
        }

        const float embSz = 38.0f * ps;
        DrawVeilEmblem(rt, engine_, D2D1::RectF(padX, 60.0f * ps, padX + embSz, 60.0f * ps + embSz), 1.25f * ps);

        if (wordmarkFmt && txtPriBr) {
            rt->DrawTextW(L"VEIL", 4, wordmarkFmt.Get(),
                          D2D1::RectF(padX + 48.0f * ps, 54.0f * ps, padX + 162.0f * ps, 102.0f * ps), txtPriBr.Get());
        }

        auto divGold = engine_.GetSolidBrush(rt, 0x45D8C29B);
        if (divGold) {
            rt->DrawLine(D2D1::Point2F(padX + 164.0f * ps, 62.0f * ps),
                         D2D1::Point2F(padX + 164.0f * ps, 98.0f * ps), divGold.Get(), 1.2f * ps);
        }

        const std::wstring tagline = L"Live Screen-Share & Privacy Veil";
        if (taglineFmt && txtSecBr) {
            rt->DrawTextW(tagline.c_str(), static_cast<UINT32>(tagline.size()), taglineFmt.Get(),
                          D2D1::RectF(padX + 182.0f * ps, 55.0f * ps, padX + 640.0f * ps, 82.0f * ps), txtSecBr.Get());
        }
        const std::wstring subCap = L"Instant Direct2D window shields, click-through regions & multi-monitor panic curtain";
        if (subCapFmt && txtMutBr) {
            rt->DrawTextW(subCap.c_str(), static_cast<UINT32>(subCap.size()), subCapFmt.Get(),
                          D2D1::RectF(padX + 182.0f * ps, 83.0f * ps, padX + 760.0f * ps, 104.0f * ps), txtMutBr.Get());
        }

        // Right-aligned Classic Modern spec badges
        auto badgeFmt = engine_.CreateTextFormat(10.8f * ps, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        struct SpecBadge {
            const wchar_t* text;
            float w;
            uint32_t borderArgb;
            uint32_t textArgb;
        };
        const SpecBadge badges[3] = {
            {L"~680 KB Portable",   132.0f * ps, 0x558B5CF6, 0xFFD4C4FF},
            {L"Zero Dependencies",  136.0f * ps, 0x555EA8FF, 0xFFB8DAFF},
            {L"C++17  \u00B7  Direct2D", 128.0f * ps, 0x55D8C29B, kChampagne}
        };
        float bx = fw - padX;
        const float by = 64.0f * ps;
        const float bh = 30.0f * ps;
        for (const auto& b : badges) {
            D2D1_RECT_F rc = D2D1::RectF(bx - b.w, by, bx, by + bh);
            DrawGlassCard(rt, engine_, rc, bh * 0.5f, 0xCC0E1422, b.borderArgb, 1.0f);
            auto bBr = engine_.GetSolidBrush(rt, b.textArgb);
            if (badgeFmt && bBr) {
                rt->DrawTextW(b.text, static_cast<UINT32>(std::wcslen(b.text)), badgeFmt.Get(), rc, bBr.Get());
            }
            bx = rc.left - 10.0f * ps;
        }
    }

    // 4. Main Centerpiece — Elevated Authentic English VEIL Studio Window
    const float stageTop = 136.0f * ps;
    const D2D1_RECT_F studioRc = D2D1::RectF(padX, stageTop, padX + static_cast<float>(studioW), stageTop + static_cast<float>(studioH));
    {
        // Multi-layered soft atmospheric elevation drop shadow
        for (int i = 10; i >= 1; --i) {
            float spread = static_cast<float>(i) * 2.8f * ps;
            float yOff = static_cast<float>(i) * 1.4f * ps;
            uint8_t a = static_cast<uint8_t>(std::max(3, 24 - i * 2));
            auto shBr = engine_.GetSolidBrush(rt, MakeArgb(a, 0, 2, 8));
            if (shBr) {
                D2D1_RECT_F sr = D2D1::RectF(studioRc.left - spread, studioRc.top - spread * 0.45f + yOff,
                                             studioRc.right + spread, studioRc.bottom + spread * 0.85f + yOff);
                rt->FillRoundedRectangle(D2D1::RoundedRect(sr, 14.0f * ps + spread * 0.35f, 14.0f * ps + spread * 0.35f), shBr.Get());
            }
        }

        // Composite pixel-sharp English Studio bitmap inside rounded glass clip
        ComPtr<ID2D1Bitmap> studioBmp;
        D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (SUCCEEDED(rt->CreateBitmap(
                D2D1::SizeU(static_cast<UINT32>(studioW), static_cast<UINT32>(studioH)),
                studioSurf.PixelData(),
                static_cast<UINT32>(studioW * 4),
                bp,
                studioBmp.Put())) && studioBmp) {
            ScopedRoundedClip clip(engine_.D2DFactory(), rt, D2D1::RoundedRect(studioRc, 14.0f * ps, 14.0f * ps));
            rt->DrawBitmap(studioBmp.Get(), studioRc, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }

        // Crisp luminous glass window rim & top specular bevel
        DrawGlassCard(rt, engine_, studioRc, 14.0f * ps, 0x00000000, 0x557FA8E8, 1.25f * ps);
        auto specBr = engine_.GetSolidBrush(rt, 0x30FFFFFF);
        if (specBr) {
            rt->DrawLine(D2D1::Point2F(studioRc.left + 22.0f * ps, studioRc.top + 1.0f),
                         D2D1::Point2F(studioRc.right - 22.0f * ps, studioRc.top + 1.0f),
                         specBr.Get(), 1.0f);
        }
    }

    // 5. Right Editorial Showcase Column — Authentic Direct2D Live Components
    const float colL = studioRc.right + 26.0f * ps;
    const float colR = fw - padX;
    const float colW = colR - colL;
    auto cardKickerFmt = engine_.CreateTextFormat(9.8f * ps, DWRITE_FONT_WEIGHT_BOLD);
    auto cardSubFmt    = engine_.CreateTextFormat(10.8f * ps, DWRITE_FONT_WEIGHT_REGULAR);
    auto tagFmt        = engine_.CreateTextFormat(8.6f * ps, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);

    auto drawShowcaseCardHeader = [&](D2D1_RECT_F cardRc, const wchar_t* kicker, const wchar_t* sub,
                                      const wchar_t* tag, uint32_t tagColor) {
        DrawGlassCard(rt, engine_, cardRc, 13.0f * ps, 0xE60D1320, 0x24FFFFFF, 1.0f);
        // Subtle top editorial accent hairline
        auto topAcc = engine_.GetSolidBrush(rt, (tagColor & 0x00FFFFFFu) | 0x66000000u);
        if (topAcc) {
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(cardRc.left + 16.0f * ps, cardRc.top + 1.0f,
                                              cardRc.left + 68.0f * ps, cardRc.top + 3.0f * ps), 1.0f, 1.0f),
                topAcc.Get());
        }
        const float px = 16.0f * ps;
        if (cardKickerFmt && goldBr) {
            rt->DrawTextW(kicker, static_cast<UINT32>(std::wcslen(kicker)), cardKickerFmt.Get(),
                          D2D1::RectF(cardRc.left + px, cardRc.top + 13.0f * ps, cardRc.right - 108.0f * ps, cardRc.top + 29.0f * ps),
                          goldBr.Get());
        }
        D2D1_RECT_F tagRc = D2D1::RectF(cardRc.right - px - 96.0f * ps, cardRc.top + 12.0f * ps,
                                        cardRc.right - px, cardRc.top + 30.0f * ps);
        DrawGlassCard(rt, engine_, tagRc, 9.0f * ps, (tagColor & 0x00FFFFFFu) | 0x22000000u,
                      (tagColor & 0x00FFFFFFu) | 0x77000000u, 1.0f);
        auto tBr = engine_.GetSolidBrush(rt, tagColor);
        if (tagFmt && tBr) {
            rt->DrawTextW(tag, static_cast<UINT32>(std::wcslen(tag)), tagFmt.Get(), tagRc, tBr.Get());
        }
        if (cardSubFmt && txtMutBr) {
            rt->DrawTextW(sub, static_cast<UINT32>(std::wcslen(sub)), cardSubFmt.Get(),
                          D2D1::RectF(cardRc.left + px, cardRc.top + 33.0f * ps, cardRc.right - px, cardRc.top + 52.0f * ps),
                          txtMutBr.Get());
        }
    };

    // Card 1: Capture-Hidden Floating Control Pill
    const D2D1_RECT_F c1 = D2D1::RectF(colL, stageTop, colR, stageTop + 132.0f * ps);
    drawShowcaseCardHeader(c1, L"FLOATING PILL", L"Corner control dock hidden from capture.",
                           L"HIDDEN IN OBS", palette::kSuccessGreen);
    {
        const float pillPad = 14.0f * ps;
        const D2D1_RECT_F pillRc = D2D1::RectF(c1.left + pillPad, c1.top + 66.0f * ps, c1.right - pillPad, c1.top + 110.0f * ps);
        const float ph = pillRc.bottom - pillRc.top;
        DrawGlassCard(rt, engine_, pillRc, ph * 0.5f, 0xF50A0F1A, 0x775EA8FF, 1.25f * ps);

        const float innerPad = 6.0f * ps;
        const float btnH = ph - 12.0f * ps;
        const float by = pillRc.top + 6.0f * ps;
        const float bGap = 4.5f * ps;
        const float badgeW = 50.0f * ps;
        D2D1_RECT_F badgeRc = D2D1::RectF(pillRc.left + innerPad, by, pillRc.left + innerPad + badgeW, by + btnH);
        DrawGlassCard(rt, engine_, badgeRc, btnH * 0.5f, 0xFF141C2D, 0x885EA8FF, 1.0f);
        const float eSz = 16.0f * ps;
        DrawVeilEmblem(rt, engine_, D2D1::RectF(badgeRc.left + 6.0f * ps, (badgeRc.top + badgeRc.bottom - eSz) * 0.5f,
                                                badgeRc.left + 6.0f * ps + eSz, (badgeRc.top + badgeRc.bottom + eSz) * 0.5f), 0.6f * ps);
        auto cntFmt = engine_.CreateTextFormat(10.5f * ps, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER,
                                               DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
        auto cntBr = engine_.GetSolidBrush(rt, palette::kAccentBlue);
        if (cntFmt && cntBr) {
            rt->DrawTextW(L"2", 1, cntFmt.Get(), D2D1::RectF(badgeRc.left + 22.0f * ps, badgeRc.top, badgeRc.right - 4.0f * ps, badgeRc.bottom), cntBr.Get());
        }

        const float availW = (pillRc.right - innerPad) - (badgeRc.right + bGap);
        const float bw = (availW - bGap * 3.0f) / 4.0f;
        float bx = badgeRc.right + bGap;
        DrawPillButton(rt, engine_, D2D1::RectF(bx, by, bx + bw, by + btnH), L"Panic", ps, false, false, palette::kDangerRose, false, 9.0f, 0.25f);
        bx += bw + bGap;
        DrawPillButton(rt, engine_, D2D1::RectF(bx, by, bx + bw, by + btnH), L"Present", ps, false, true, palette::kSuccessGreen, true, 8.8f, 0.0f);
        bx += bw + bGap;
        DrawPillButton(rt, engine_, D2D1::RectF(bx, by, bx + bw, by + btnH), L"Region", ps, false, false, palette::kAccentBlue, false, 8.8f, 0.0f);
        bx += bw + bGap;
        DrawPillButton(rt, engine_, D2D1::RectF(bx, by, bx + bw, by + btnH), L"Pick", ps, false, false, palette::kAccentViolet, false, 8.8f, 0.0f);
    }

    // Card 2: Live Click-Through Region Veil (Diagonal Hatch Grid)
    const D2D1_RECT_F c2 = D2D1::RectF(colL, c1.bottom + 18.0f * ps, colR, c1.bottom + 18.0f * ps + 234.0f * ps);
    drawShowcaseCardHeader(c2, L"REGION VEIL", L"Draggable mask with Click-Through & Peek.",
                           L"ON STREAM", palette::kAccentBlue);
    {
        const float m = 16.0f * ps;
        const D2D1_RECT_F stageRc = D2D1::RectF(c2.left + m, c2.top + 60.0f * ps, c2.right - m, c2.bottom - m);
        DrawGlassCard(rt, engine_, stageRc, 10.0f * ps, 0xFF0A101D, 0x1AFFFFFF, 1.0f);
        {
            ScopedAxisClip stageClip(rt, stageRc);
            auto monoFmt = engine_.CreateTextFormat(9.5f * ps, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_LEADING,
                                                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
            auto dimCodeBr = engine_.GetSolidBrush(rt, 0xFF455773);
            const wchar_t* secretRows[5] = {
                L"DISCORD_DM: \"prod key is live\"",
                L"STRIPE_KEY=sk_live_98a7c4...",
                L"BANK_IBAN=TR42 0006 2001...",
                L"AUTH_TOKEN=eyJhbGciOiJI...",
                L"SSH_PASS=9vK!pL2#qX8..."
            };
            for (int i = 0; i < 5; ++i) {
                if (monoFmt && dimCodeBr) {
                    float ly = stageRc.top + (12.0f + i * 26.0f) * ps;
                    rt->DrawTextW(secretRows[i], static_cast<UINT32>(std::wcslen(secretRows[i])), monoFmt.Get(),
                                  D2D1::RectF(stageRc.left + 12.0f * ps, ly, stageRc.right - 12.0f * ps, ly + 20.0f * ps),
                                  dimCodeBr.Get());
                }
            }

            StyleSettings hatchStyle;
            hatchStyle.style = VeilStyle::DiagonalHatchGrid;
            hatchStyle.primaryColor = 0xFF0E1524;
            hatchStyle.accentColor = 0xFF5EA8FF;
            hatchStyle.opacity = 0.86f;
            hatchStyle.cornerRadius = 10.0f;
            hatchStyle.showBadge = true;
            D2D1_RECT_F veilRc = D2D1::RectF(stageRc.left + 8.0f * ps, stageRc.top + 8.0f * ps,
                                             stageRc.right - 8.0f * ps, stageRc.bottom - 8.0f * ps);
            DrawVeilSurface(rt, engine_, veilRc, hatchStyle, L"PRIVATE CHAT", 0.88f * ps, 1.0f, true, L"CLICK-THROUGH", true);
        }
    }

    // Card 3: Multi-Monitor Instant Panic Veil
    const D2D1_RECT_F c3 = D2D1::RectF(colL, c2.bottom + 18.0f * ps, colR, studioRc.bottom);
    drawShowcaseCardHeader(c3, L"PANIC CURTAIN", L"Animated shield across every display.",
                           L"CTRL+SHIFT+SPC", palette::kDangerRose);
    {
        const float m = 16.0f * ps;
        const D2D1_RECT_F panRc = D2D1::RectF(c3.left + m, c3.top + 60.0f * ps, c3.right - m, c3.bottom - m);
        {
            ScopedRoundedClip panClip(engine_.D2DFactory(), rt, D2D1::RoundedRect(panRc, 10.0f * ps, 10.0f * ps));
            auto panBg = engine_.GetSolidBrush(rt, 0xFF070A12);
            if (panBg) rt->FillRectangle(panRc, panBg.Get());

            float pcx = (panRc.left + panRc.right) * 0.5f;
            float pcy = (panRc.top + panRc.bottom) * 0.5f;
            D2D1_GRADIENT_STOP pStops[2] = {
                {0.0f, ArgbToD2D(0x365EA8FF)},
                {1.0f, ArgbToD2D(0x00070A12)}
            };
            ComPtr<ID2D1GradientStopCollection> pgsc;
            ComPtr<ID2D1RadialGradientBrush> pgrad;
            if (SUCCEEDED(rt->CreateGradientStopCollection(pStops, 2, pgsc.Put())) &&
                SUCCEEDED(rt->CreateRadialGradientBrush(
                    D2D1::RadialGradientBrushProperties(D2D1::Point2F(pcx, pcy), D2D1::Point2F(0, 0),
                                                        (panRc.right - panRc.left) * 0.55f, (panRc.bottom - panRc.top) * 0.65f),
                    pgsc.Get(), pgrad.Put()))) {
                rt->FillRectangle(panRc, pgrad.Get());
            }

            float eSz = 38.0f * ps;
            DrawVeilEmblem(rt, engine_, D2D1::RectF(pcx - eSz * 0.5f, pcy - 44.0f * ps,
                                                    pcx + eSz * 0.5f, pcy - 44.0f * ps + eSz), 1.0f * ps);

            auto pTitleFmt = engine_.CreateTextFormat(13.0f * ps, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
            auto pSubFmt   = engine_.CreateTextFormat(9.8f * ps, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_CENTER);
            const std::wstring pt = L"SCREEN PROTECTED";
            const std::wstring psb = L"Press Esc or hotkey to resume stream";
            if (pTitleFmt && txtPriBr) {
                rt->DrawTextW(pt.c_str(), static_cast<UINT32>(pt.size()), pTitleFmt.Get(),
                              D2D1::RectF(panRc.left + 8.0f * ps, pcy + 2.0f * ps, panRc.right - 8.0f * ps, pcy + 24.0f * ps),
                              txtPriBr.Get());
            }
            if (pSubFmt && txtMutBr) {
                rt->DrawTextW(psb.c_str(), static_cast<UINT32>(psb.size()), pSubFmt.Get(),
                              D2D1::RectF(panRc.left + 8.0f * ps, pcy + 24.0f * ps, panRc.right - 8.0f * ps, pcy + 44.0f * ps),
                              txtMutBr.Get());
            }
        }
        DrawGlassCard(rt, engine_, panRc, 10.0f * ps, 0x00000000, 0x55F43F5E, 1.1f * ps);
    }

    // 6. Bottom Classic Modern Architectural Specification Strip
    {
        const float stripTop = 796.0f * ps;
        const float stripBot = 864.0f * ps;
        if (hairBr) {
            rt->DrawLine(D2D1::Point2F(padX, stripTop), D2D1::Point2F(fw - padX, stripTop), hairBr.Get(), 1.0f);
        }
        auto accentDash = engine_.GetSolidBrush(rt, 0x99D8C29B);
        if (accentDash) {
            rt->DrawLine(D2D1::Point2F(padX, stripTop), D2D1::Point2F(padX + 74.0f * ps, stripTop), accentDash.Get(), 1.8f * ps);
        }

        struct Pillar {
            const wchar_t* num;
            const wchar_t* head;
            const wchar_t* desc;
        };
        const Pillar pillars[4] = {
            {L"01", L"CAPTURE STEALTH",     L"WDA_EXCLUDEFROMCAPTURE Studio & Pill"},
            {L"02", L"4 DIRECT2D STYLES",   L"Frosted \u00B7 Obsidian \u00B7 Hatch \u00B7 Minimal"},
            {L"03", L"MONITOR-HZ VSYNC",    L"DwmFlush 60\u2013360+ Hz \u00B7 0% Idle CPU"},
            {L"04", L"FAIL-SAFE RECOVERY",  L"Auto Desktop Icon Restore & Atomic JSON"}
        };

        auto numFmt  = makeSerifFmt(18.0f * ps, DWRITE_FONT_WEIGHT_BOLD);
        auto headFmt = engine_.CreateTextFormat(10.5f * ps, DWRITE_FONT_WEIGHT_BOLD);
        auto descFmt = engine_.CreateTextFormat(11.0f * ps, DWRITE_FONT_WEIGHT_REGULAR);
        const float totalW = fw - padX * 2.0f;
        const float segW = totalW / 4.0f;

        for (int i = 0; i < 4; ++i) {
            float sx = padX + static_cast<float>(i) * segW;
            if (i > 0 && hairBr) {
                rt->DrawLine(D2D1::Point2F(sx, stripTop + 14.0f * ps),
                             D2D1::Point2F(sx, stripBot - 8.0f * ps), hairBr.Get(), 1.0f);
            }
            float tx = sx + (i == 0 ? 0.0f : 20.0f * ps);
            if (numFmt && goldBr) {
                rt->DrawTextW(pillars[i].num, static_cast<UINT32>(std::wcslen(pillars[i].num)), numFmt.Get(),
                              D2D1::RectF(tx, stripTop + 14.0f * ps, tx + 34.0f * ps, stripBot - 8.0f * ps), goldBr.Get());
            }
            if (headFmt && txtPriBr) {
                rt->DrawTextW(pillars[i].head, static_cast<UINT32>(std::wcslen(pillars[i].head)), headFmt.Get(),
                              D2D1::RectF(tx + 36.0f * ps, stripTop + 16.0f * ps, sx + segW - 12.0f * ps, stripTop + 34.0f * ps),
                              txtPriBr.Get());
            }
            if (descFmt && txtMutBr) {
                rt->DrawTextW(pillars[i].desc, static_cast<UINT32>(std::wcslen(pillars[i].desc)), descFmt.Get(),
                              D2D1::RectF(tx + 36.0f * ps, stripTop + 34.0f * ps, sx + segW - 12.0f * ps, stripBot - 6.0f * ps),
                              txtMutBr.Get());
            }
        }
    }

    (void)colW;
    if (!posterSurf.EndDrawOnly() || !posterSurf.PixelData()) return false;
    return engine_.SaveBgraToPng(pngPath, width, height, posterSurf.PixelData());
}

// ============================================================================
// Rendering
// ============================================================================

void MainWindow::Paint() {
    if (!hwnd_) return;
    RECT cr = {};
    ::GetClientRect(hwnd_, &cr);
    int w = std::max(1, static_cast<int>(cr.right - cr.left));
    int h = std::max(1, static_cast<int>(cr.bottom - cr.top));
    if (!canvas_.EnsureTarget(engine_, hwnd_, w, h)) return;

    auto* rt = canvas_.BeginDraw();
    if (!rt) return;

    RenderScene(rt, static_cast<float>(w), static_cast<float>(h), CurrentScale());
    canvas_.EndDraw();
}

void MainWindow::RenderScene(ID2D1RenderTarget* rt, float fw, float fh, float s) {
    clickItems_.clear();
    rt->Clear(ArgbToD2D(palette::kBgBase));

    // Subtle Noir Glass radial ambient background glow
    D2D1_GRADIENT_STOP glowStops[2] = {
        {0.0f, ArgbToD2D(0x165EA8FF)},
        {1.0f, ArgbToD2D(0x000A0D14)}
    };
    ComPtr<ID2D1GradientStopCollection> gsc;
    ComPtr<ID2D1RadialGradientBrush> rgrad;
    if (SUCCEEDED(rt->CreateGradientStopCollection(glowStops, 2, gsc.Put())) &&
        SUCCEEDED(rt->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(fw * 0.25f, 0.0f), D2D1::Point2F(0, 0), fw * 0.6f, fh * 0.45f),
            gsc.Get(), rgrad.Put()))) {
        rt->FillRectangle(D2D1::RectF(0, 0, fw, fh), rgrad.Get());
    }

    float topH = 54.0f * s;
    float sideW = 216.0f * s;

    RenderTopBar(rt, fw, s);
    RenderSidebar(rt, fh, s);

    // Content area
    float pad = 20.0f * s;
    D2D1_RECT_F content = D2D1::RectF(sideW + pad, topH + 14.0f * s, fw - pad, fh - 16.0f * s);

    // Optional recovery status toast banner at top of content
    rcToastClose_ = {};
    if (!statusNotice_.empty()) {
        D2D1_RECT_F toast = D2D1::RectF(content.left, content.top, content.right, content.top + 32.0f * s);
        DrawGlassCard(rt, engine_, toast, 8.0f * s, 0xFF132620, palette::kSuccessGreen, 1.0f);
        auto fmt = engine_.CreateTextFormat(11.5f * s, DWRITE_FONT_WEIGHT_MEDIUM);
        auto br = engine_.GetSolidBrush(rt, 0xFFD1FAE5);
        if (fmt && br) {
            rt->DrawTextW(statusNotice_.c_str(), static_cast<UINT32>(statusNotice_.size()), fmt.Get(),
                          D2D1::RectF(toast.left + 12.0f * s, toast.top, toast.right - 38.0f * s, toast.bottom), br.Get());
        }
        rcToastClose_ = D2D1::RectF(toast.right - 28.0f * s, toast.top + 4.0f * s, toast.right - 6.0f * s, toast.bottom - 4.0f * s);
        uint64_t tKey = MakeItemKey(kActDismissToast, -1);
        int cIdx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({rcToastClose_, kActDismissToast, -1, {}, nullptr, tKey});
        float hb = TrackHoverAnim(tKey, hoverItemIdx_ == cIdx || hoveredAnimKey_ == tKey);
        DrawPillButton(rt, engine_, rcToastClose_, L"\u00D7", s, hoverItemIdx_ == cIdx, false, palette::kSuccessGreen, false, 11.0f, hb);
        content.top = toast.bottom + 10.0f * s;
    }

    // Smooth tab content fade + subtle upward slide
    D2D1_RECT_F animContent = content;
    animContent.top += animTabSlideDip_ * s;
    ComPtr<ID2D1Layer> tabFadeLayer;
    bool pushedTabFade = false;
    if (animTabAlpha_ < 0.995f && SUCCEEDED(rt->CreateLayer(tabFadeLayer.Put())) && tabFadeLayer) {
        rt->PushLayer(D2D1::LayerParameters(content, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                            D2D1::IdentityMatrix(), animTabAlpha_),
                      tabFadeLayer.Get());
        pushedTabFade = true;
    }

    switch (activeTab_) {
        case StudioTab::LiveShields:      RenderTabLiveShields(rt, animContent, s); break;
        case StudioTab::RulesProfiles:    RenderTabRulesProfiles(rt, animContent, s); break;
        case StudioTab::Appearance:       RenderTabAppearance(rt, animContent, s); break;
        case StudioTab::ShortcutsPresent: RenderTabShortcuts(rt, animContent, s); break;
    }

    if (pushedTabFade) {
        rt->PopLayer();
    }

    if (tourActive_) {
        RenderSpotlightTour(rt, fw, fh, s);
    }
}

void MainWindow::RenderTopBar(ID2D1RenderTarget* rt, float fw, float s) {
    float topH = 54.0f * s;
    Lang lang = CurrentLang();

    // Subtle glass header surface + divider
    auto barBg = engine_.GetSolidBrush(rt, 0xCC0D121D);
    auto divBr = engine_.GetSolidBrush(rt, palette::kBorderSubtle);
    auto txtBr = engine_.GetSolidBrush(rt, palette::kTextPrimary);
    auto subBr = engine_.GetSolidBrush(rt, palette::kTextSecondary);
    if (barBg) rt->FillRectangle(D2D1::RectF(0, 0, fw, topH), barBg.Get());
    if (divBr) rt->DrawLine(D2D1::Point2F(0, topH), D2D1::Point2F(fw, topH), divBr.Get(), 1.0f);

    // Right controls (built right-to-left)
    float cy = topH * 0.5f;
    float btnH = 26.0f * s;
    float rx = fw - 12.0f * s;

    auto addTopBtn = [&](float w, int action, const std::wstring& lbl, bool active, uint32_t acc = palette::kAccentBlue, bool filled = false) -> D2D1_RECT_F {
        D2D1_RECT_F rc = D2D1::RectF(rx - w, cy - btnH * 0.5f, rx, cy + btnH * 0.5f);
        uint64_t key = MakeItemKey(action, -1);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({rc, action, -1, {}, nullptr, key});
        float hb = TrackHoverAnim(key, hoverItemIdx_ == idx || hoveredAnimKey_ == key);
        DrawPillButton(rt, engine_, rc, lbl, s, hoverItemIdx_ == idx, active, acc, filled, 11.0f, hb);
        rx = rc.left - 5.0f * s;
        return rc;
    };

    // Window controls: Close, Max, Min
    addTopBtn(30.0f * s, kActWinClose, L"\u00D7", false, palette::kDangerRose);
    addTopBtn(30.0f * s, kActWinMax, (hwnd_ && ::IsZoomed(hwnd_)) ? L"\u2750" : L"\u25A1", false);
    addTopBtn(30.0f * s, kActWinMin, L"\u2014", false);
    rx -= 8.0f * s;

    // ? Spotlight Tour button
    D2D1_RECT_F rcHelp = addTopBtn(28.0f * s, kActStartTour, L"?", tourActive_, palette::kAccentViolet, tourActive_);
    rx -= 6.0f * s;

    // Scale group: - | 100% | +
    std::wstring pctStr = std::to_wstring(config_.uiScalePercent) + L"%";
    addTopBtn(26.0f * s, kActScaleUp, L"+", false);
    addTopBtn(48.0f * s, kActScaleReset, pctStr, config_.uiScalePercent != 100);
    addTopBtn(26.0f * s, kActScaleDown, L"\u2212", false);
    rx -= 8.0f * s;

    // Language group: OTO | TR | EN
    addTopBtn(32.0f * s, kActLangEn, Tr(lang, StrId::LangEn), config_.language == "en");
    addTopBtn(32.0f * s, kActLangTr, Tr(lang, StrId::LangTr), config_.language == "tr");
    D2D1_RECT_F rcLangAuto = addTopBtn(42.0f * s, kActLangAuto, Tr(lang, StrId::LangAuto), config_.language == "auto");

    // Brand emblem + wordmark + active profile pill (responsive against right controls!)
    float embSz = 26.0f * s;
    DrawVeilEmblem(rt, engine_, D2D1::RectF(16.0f * s, (topH - embSz) * 0.5f, 16.0f * s + embSz, (topH + embSz) * 0.5f), s * 0.9f);

    float leftMax = rcLangAuto.left - 14.0f * s;
    auto brandFmt = engine_.CreateTextFormat(16.0f * s, DWRITE_FONT_WEIGHT_BOLD);
    auto subFmt = engine_.CreateTextFormat(11.0f * s, DWRITE_FONT_WEIGHT_MEDIUM);
    if (brandFmt && txtBr) {
        rt->DrawTextW(L"VEIL", 4, brandFmt.Get(), D2D1::RectF(50.0f * s, 8.0f * s, 120.0f * s, 32.0f * s), txtBr.Get());
    }
    std::wstring subtitle = Tr(lang, StrId::AppSubtitle);
    float subRight = std::min(256.0f * s, leftMax - 8.0f * s);
    if (subFmt && subBr && subRight > 90.0f * s) {
        rt->DrawTextW(subtitle.c_str(), static_cast<UINT32>(subtitle.size()), subFmt.Get(),
                      D2D1::RectF(50.0f * s, 28.0f * s, subRight, 46.0f * s), subBr.Get());
    }

    if (leftMax > 320.0f * s) {
        std::wstring profLabel = Utf8ToWide(config_.ActiveProfile().name);
        D2D1_RECT_F profChip = D2D1::RectF(264.0f * s, 14.0f * s, std::min(372.0f * s, leftMax), 40.0f * s);
        DrawGlassCard(rt, engine_, profChip, 13.0f * s, 0xFF151E30, 0x555EA8FF, 1.0f);
        auto chipFmt = engine_.CreateTextFormat(11.0f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        auto accentBr = engine_.GetSolidBrush(rt, palette::kAccentBlue);
        if (chipFmt && accentBr) {
            rt->DrawTextW(profLabel.c_str(), static_cast<UINT32>(profLabel.size()), chipFmt.Get(), profChip, accentBr.Get());
        }
    }

    // Tour Step 0 target spans Language + Scale + ? controls
    tourTargetRects_[0] = D2D1::RectF(rcLangAuto.left - 6.0f * s, rcLangAuto.top - 4.0f * s,
                                      rcHelp.right + 6.0f * s, rcHelp.bottom + 4.0f * s);
}

void MainWindow::RenderSidebar(ID2D1RenderTarget* rt, float fh, float s) {
    float topH = 54.0f * s;
    float sideW = 216.0f * s;
    Lang lang = CurrentLang();

    auto bgBr = engine_.GetSolidBrush(rt, 0xFF0C101A);
    auto divBr = engine_.GetSolidBrush(rt, palette::kBorderSubtle);
    if (bgBr) rt->FillRectangle(D2D1::RectF(0, topH, sideW, fh), bgBr.Get());
    if (divBr) rt->DrawLine(D2D1::Point2F(sideW, topH), D2D1::Point2F(sideW, fh), divBr.Get(), 1.0f);

    const StrId tabLabels[4] = {
        StrId::TabLiveShields,
        StrId::TabRulesProfiles,
        StrId::TabAppearance,
        StrId::TabShortcutsPres
    };
    const wchar_t* tabGlyphs[4] = {L"\u25C8", L"\u2699", L"\u25D0", L"\u2318"};

    float y = topH + 18.0f * s;
    float pad = 12.0f * s;
    float itemH = 40.0f * s;
    float stride = itemH + 6.0f * s;

    // Sliding active glass highlight capsule + glowing vertical bar
    {
        float slideY = y + std::clamp(animTabSlot_, 0.0f, 3.0f) * stride;
        D2D1_RECT_F activePill = D2D1::RectF(pad, slideY, sideW - pad, slideY + itemH);
        DrawGlassCard(rt, engine_, activePill, 9.0f * s, 0xFF172236, 0x665EA8FF, 1.0f);
        auto bar = engine_.GetSolidBrush(rt, palette::kAccentBlue);
        if (bar) {
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(activePill.left + 3.0f * s, activePill.top + 8.0f * s,
                                              activePill.left + 6.5f * s, activePill.bottom - 8.0f * s),
                                  2.0f * s, 2.0f * s),
                bar.Get());
        }
    }

    for (int i = 0; i < 4; ++i) {
        D2D1_RECT_F rc = D2D1::RectF(pad, y, sideW - pad, y + itemH);
        uint64_t key = MakeItemKey(kActSelectTab, i);
        int cIdx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({rc, kActSelectTab, i, {}, nullptr, key});

        bool active = (static_cast<int>(activeTab_) == i);
        float hb = TrackHoverAnim(key, hoverItemIdx_ == cIdx || hoveredAnimKey_ == key);
        if (!active && hb > 0.005f) {
            uint32_t hFill = LerpArgb(0x00121928, 0xFF121928, hb);
            uint32_t hRim = LerpArgb(0x00FFFFFF, palette::kBorderSubtle, hb);
            DrawGlassCard(rt, engine_, rc, 9.0f * s, hFill, hRim, 1.0f);
        }

        auto fmt = engine_.CreateTextFormat(12.5f * s, active ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM);
        uint32_t tCol = active ? palette::kTextPrimary : LerpArgb(palette::kTextSecondary, palette::kTextPrimary, hb * 0.65f);
        auto txtBr = engine_.GetSolidBrush(rt, tCol);
        std::wstring lbl = std::wstring(tabGlyphs[i]) + L"  " + Tr(lang, tabLabels[i]);
        if (fmt && txtBr) {
            rt->DrawTextW(lbl.c_str(), static_cast<UINT32>(lbl.size()), fmt.Get(),
                          D2D1::RectF(rc.left + 14.0f * s, rc.top, rc.right - 8.0f * s, rc.bottom), txtBr.Get());
        }

        if (i == 1) tourTargetRects_[2] = rc;
        if (i == 2) tourTargetRects_[3] = rc;
        if (i == 3) tourTargetRects_[4] = rc;
        y += stride;
    }

    // Bottom Live Telemetry Status Card
    D2D1_RECT_F footer = D2D1::RectF(pad, fh - 98.0f * s, sideW - pad, fh - 14.0f * s);
    DrawGlassCard(rt, engine_, footer, 10.0f * s, palette::kBgCard, palette::kBorderSubtle, 1.0f);

    int count = overlays_.TotalActiveCount();
    std::wstring cntLine = std::to_wstring(count) + L" " + Tr(lang, StrId::StatusProtected);

    auto fTitle = engine_.CreateTextFormat(12.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    auto fSub = engine_.CreateTextFormat(10.5f * s, DWRITE_FONT_WEIGHT_MEDIUM);
    auto dotBr = engine_.GetSolidBrush(rt, overlays_.IsPanicActive() ? palette::kDangerRose : (count > 0 ? palette::kSuccessGreen : palette::kAccentBlue));
    auto tBr = engine_.GetSolidBrush(rt, palette::kTextPrimary);
    auto sBr = engine_.GetSolidBrush(rt, config_.excludeFromCapture ? palette::kSuccessGreen : palette::kWarningAmber);

    if (dotBr) {
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(footer.left + 16.0f * s, footer.top + 24.0f * s), 4.5f * s, 4.5f * s), dotBr.Get());
    }
    if (fTitle && tBr) {
        rt->DrawTextW(cntLine.c_str(), static_cast<UINT32>(cntLine.size()), fTitle.Get(),
                      D2D1::RectF(footer.left + 28.0f * s, footer.top + 12.0f * s, footer.right - 10.0f * s, footer.top + 36.0f * s), tBr.Get());
    }
    std::wstring stealth = Tr(lang, config_.excludeFromCapture ? StrId::StatusStealthOn : StrId::StatusStealthOff);
    if (fSub && sBr) {
        rt->DrawTextW(stealth.c_str(), static_cast<UINT32>(stealth.size()), fSub.Get(),
                      D2D1::RectF(footer.left + 12.0f * s, footer.top + 42.0f * s, footer.right - 10.0f * s, footer.bottom - 10.0f * s), sBr.Get());
    }
}

void MainWindow::RenderTabLiveShields(ID2D1RenderTarget* rt, D2D1_RECT_F area, float s) {
    Lang lang = CurrentLang();
    float w = area.right - area.left;
    float y = area.top;

    auto secFmt = engine_.CreateTextFormat(13.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    auto rowTitleFmt = engine_.CreateTextFormat(12.2f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    auto rowSubFmt = engine_.CreateTextFormat(10.8f * s, DWRITE_FONT_WEIGHT_REGULAR);
    auto txtBr = engine_.GetSolidBrush(rt, palette::kTextPrimary);
    auto subBr = engine_.GetSolidBrush(rt, palette::kTextSecondary);

    // 1. Quick Privacy Actions Bar
    D2D1_RECT_F qaCard = D2D1::RectF(area.left, y, area.right, y + 76.0f * s);
    DrawGlassCard(rt, engine_, qaCard, 12.0f * s, palette::kBgCard, palette::kBorderSubtle, 1.0f);
    // Focus tour highlight neatly on the Pick/Region/Panic action cluster
    tourTargetRects_[1] = D2D1::RectF(qaCard.left + 12.0f * s, qaCard.top + 30.0f * s,
                                      qaCard.left + 12.0f * s + (w - 24.0f * s) * 0.74f, qaCard.bottom - 6.0f * s);

    std::wstring qaTitle = Tr(lang, StrId::QuickActionsTitle);
    if (secFmt && txtBr) {
        rt->DrawTextW(qaTitle.c_str(), static_cast<UINT32>(qaTitle.size()), secFmt.Get(),
                      D2D1::RectF(qaCard.left + 14.0f * s, qaCard.top + 8.0f * s, qaCard.right - 14.0f * s, qaCard.top + 28.0f * s), txtBr.Get());
    }

    float gap = 10.0f * s;
    float btnW = (w - 28.0f * s - gap * 3.0f) / 4.0f;
    float by = qaCard.top + 34.0f * s;
    float bh = 32.0f * s;

    auto addQaBtn = [&](int slot, int action, StrId lbl, uint32_t acc, bool active, bool filled) {
        D2D1_RECT_F rc = D2D1::RectF(qaCard.left + 14.0f * s + slot * (btnW + gap), by,
                                     qaCard.left + 14.0f * s + slot * (btnW + gap) + btnW, by + bh);
        uint64_t key = MakeItemKey(action, slot);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({rc, action, -1, {}, nullptr, key});
        float hb = TrackHoverAnim(key, hoverItemIdx_ == idx || hoveredAnimKey_ == key);
        DrawPillButton(rt, engine_, rc, Tr(lang, lbl), s, hoverItemIdx_ == idx, active, acc, filled, 11.8f, hb);
    };

    addQaBtn(0, kActPickWindow, StrId::BtnPickWindow, palette::kAccentViolet, overlays_.IsWindowPickerActive(), true);
    addQaBtn(1, kActDrawRegion, StrId::BtnDrawRegion, palette::kAccentBlue, overlays_.IsRegionSnipActive(), true);
    addQaBtn(2, kActTogglePanic, overlays_.IsPanicActive() ? StrId::BtnPanicActive : StrId::BtnPanicVeil,
             palette::kDangerRose, overlays_.IsPanicActive(), overlays_.IsPanicActive());
    addQaBtn(3, kActClearAll, StrId::BtnClearAll, palette::kWarningAmber, false, false);

    y = qaCard.bottom + 14.0f * s;

    // 2. Open Windows Section (top half) + Active Region Veils (bottom section)
    float remainH = area.bottom - y;
    float regionsH = std::min(168.0f * s, remainH * 0.34f);
    float winH = remainH - regionsH - 12.0f * s;

    D2D1_RECT_F winCard = D2D1::RectF(area.left, y, area.right, y + winH);
    DrawGlassCard(rt, engine_, winCard, 12.0f * s, palette::kBgElevated, palette::kBorderSubtle, 1.0f);

    std::wstring owTitle = Tr(lang, StrId::OpenWindowsTitle);
    if (secFmt && txtBr) {
        rt->DrawTextW(owTitle.c_str(), static_cast<UINT32>(owTitle.size()), secFmt.Get(),
                      D2D1::RectF(winCard.left + 14.0f * s, winCard.top + 10.0f * s, winCard.right - 110.0f * s, winCard.top + 32.0f * s), txtBr.Get());
    }
    D2D1_RECT_F rcRef = D2D1::RectF(winCard.right - 90.0f * s, winCard.top + 8.0f * s, winCard.right - 12.0f * s, winCard.top + 32.0f * s);
    {
        uint64_t key = MakeItemKey(kActRefreshWindows, -1);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({rcRef, kActRefreshWindows, -1, {}, nullptr, key});
        float hb = TrackHoverAnim(key, hoverItemIdx_ == idx || hoveredAnimKey_ == key);
        DrawPillButton(rt, engine_, rcRef, Tr(lang, StrId::BtnRefresh), s, hoverItemIdx_ == idx, false, palette::kAccentBlue, false, 11.0f, hb);
    }

    D2D1_RECT_F listClip = D2D1::RectF(winCard.left + 10.0f * s, winCard.top + 40.0f * s, winCard.right - 10.0f * s, winCard.bottom - 10.0f * s);
    rcWinListArea_ = listClip;
    float rowH = 44.0f * s;
    float totalListH = static_cast<float>(openWindows_.size()) * (rowH + 6.0f * s);
    maxScrollY_ = std::max(0.0f, totalListH - (listClip.bottom - listClip.top));
    scrollOffsetY_ = std::clamp(scrollOffsetY_, 0.0f, maxScrollY_);

    {
        ScopedAxisClip clip(rt, listClip);
        if (openWindows_.empty()) {
            std::wstring empty = Tr(lang, StrId::NoOpenWindows);
            if (rowSubFmt && subBr) {
                rt->DrawTextW(empty.c_str(), static_cast<UINT32>(empty.size()), rowSubFmt.Get(),
                              D2D1::RectF(listClip.left + 8.0f * s, listClip.top + 10.0f * s, listClip.right, listClip.top + 36.0f * s), subBr.Get());
            }
        } else {
            float ry = listClip.top - scrollOffsetY_;
            for (size_t i = 0; i < openWindows_.size(); ++i) {
                const auto& win = openWindows_[i];
                D2D1_RECT_F rr = D2D1::RectF(listClip.left, ry, listClip.right, ry + rowH);
                ry += rowH + 6.0f * s;
                if (rr.bottom < listClip.top || rr.top > listClip.bottom) continue;

                bool shielded = overlays_.IsWindowShielded(win.hwnd);
                DrawGlassCard(rt, engine_, rr, 8.0f * s, shielded ? 0xFF162235 : palette::kBgCard,
                              shielded ? 0x665EA8FF : palette::kBorderSubtle, 1.0f);

                if (rowTitleFmt && txtBr) {
                    rt->DrawTextW(win.titleW.c_str(), static_cast<UINT32>(win.titleW.size()), rowTitleFmt.Get(),
                                  D2D1::RectF(rr.left + 12.0f * s, rr.top + 4.0f * s, rr.right - 120.0f * s, rr.top + 23.0f * s), txtBr.Get());
                }
                std::wstring subLine = win.processNameW;
                if (shielded) subLine += L"  •  " + std::wstring(Tr(lang, StrId::StatusShielded));
                if (rowSubFmt && subBr) {
                    rt->DrawTextW(subLine.c_str(), static_cast<UINT32>(subLine.size()), rowSubFmt.Get(),
                                  D2D1::RectF(rr.left + 12.0f * s, rr.top + 22.0f * s, rr.right - 120.0f * s, rr.bottom - 4.0f * s), subBr.Get());
                }

                D2D1_RECT_F actRc = D2D1::RectF(rr.right - 98.0f * s, rr.top + 8.0f * s, rr.right - 10.0f * s, rr.bottom - 8.0f * s);
                uint64_t key = MakeItemKey(kActToggleWindowShield, static_cast<int>(i), {}, win.hwnd);
                int cIdx = static_cast<int>(clickItems_.size());
                clickItems_.push_back({actRc, kActToggleWindowShield, static_cast<int>(i), {}, win.hwnd, key});
                float hb = TrackHoverAnim(key, hoverItemIdx_ == cIdx || hoveredAnimKey_ == key);
                DrawPillButton(rt, engine_, actRc, Tr(lang, shielded ? StrId::BtnUnshield : StrId::BtnShield), s,
                               hoverItemIdx_ == cIdx, shielded, shielded ? palette::kDangerRose : palette::kAccentBlue, shielded, 11.0f, hb);
            }
        }
    }

    // 3. Active Region Veils Card
    D2D1_RECT_F regCard = D2D1::RectF(area.left, winCard.bottom + 12.0f * s, area.right, area.bottom);
    DrawGlassCard(rt, engine_, regCard, 12.0f * s, palette::kBgElevated, palette::kBorderSubtle, 1.0f);

    std::wstring regTitle = Tr(lang, StrId::ActiveRegionsTitle);
    if (secFmt && txtBr) {
        rt->DrawTextW(regTitle.c_str(), static_cast<UINT32>(regTitle.size()), secFmt.Get(),
                      D2D1::RectF(regCard.left + 14.0f * s, regCard.top + 10.0f * s, regCard.right - 14.0f * s, regCard.top + 30.0f * s), txtBr.Get());
    }

    auto regions = overlays_.GetActiveRegions();
    D2D1_RECT_F regClip = D2D1::RectF(regCard.left + 10.0f * s, regCard.top + 38.0f * s, regCard.right - 10.0f * s, regCard.bottom - 8.0f * s);
    rcRegListArea_ = regClip;
    float totalRegH = static_cast<float>(regions.size()) * 42.0f * s;
    maxRegionsScrollY_ = std::max(0.0f, totalRegH - (regClip.bottom - regClip.top));
    regionsScrollY_ = std::clamp(regionsScrollY_, 0.0f, maxRegionsScrollY_);

    {
        ScopedAxisClip regClipGuard(rt, regClip);
        if (regions.empty()) {
            std::wstring empty = Tr(lang, StrId::NoActiveRegions);
            if (rowSubFmt && subBr) {
                rt->DrawTextW(empty.c_str(), static_cast<UINT32>(empty.size()), rowSubFmt.Get(),
                              D2D1::RectF(regClip.left + 4.0f * s, regClip.top + 6.0f * s, regClip.right, regClip.top + 32.0f * s), subBr.Get());
            }
        } else {
            float ry = regClip.top - regionsScrollY_;
            for (size_t i = 0; i < regions.size(); ++i) {
                const auto& reg = regions[i];
                D2D1_RECT_F rr = D2D1::RectF(regClip.left, ry, regClip.right, ry + 36.0f * s);
                ry += 42.0f * s;
                if (rr.bottom < regClip.top || rr.top > regClip.bottom) continue;
                DrawGlassCard(rt, engine_, rr, 8.0f * s, palette::kBgCard, palette::kBorderSubtle, 1.0f);

                int rw = static_cast<int>(reg.bounds.right - reg.bounds.left);
                int rh = static_cast<int>(reg.bounds.bottom - reg.bounds.top);
                std::wstring infoStr = Utf8ToWide(reg.name) + L"  (" + std::to_wstring(rw) + L"\u00D7" + std::to_wstring(rh) + L")";
                if (rowTitleFmt && txtBr) {
                    rt->DrawTextW(infoStr.c_str(), static_cast<UINT32>(infoStr.size()), rowTitleFmt.Get(),
                                  D2D1::RectF(rr.left + 12.0f * s, rr.top, rr.right - 260.0f * s, rr.bottom), txtBr.Get());
                }

                float bx = rr.right - 8.0f * s;
                auto addRegBtn = [&](float bw, int act, StrId lbl, bool active, uint32_t acc) {
                    D2D1_RECT_F rc = D2D1::RectF(bx - bw, rr.top + 5.0f * s, bx, rr.bottom - 5.0f * s);
                    uint64_t key = MakeItemKey(act, static_cast<int>(i), reg.id);
                    int idx = static_cast<int>(clickItems_.size());
                    clickItems_.push_back({rc, act, static_cast<int>(i), reg.id, nullptr, key});
                    float hb = TrackHoverAnim(key, hoverItemIdx_ == idx || hoveredAnimKey_ == key);
                    DrawPillButton(rt, engine_, rc, Tr(lang, lbl), s, hoverItemIdx_ == idx, active, acc, active, 10.5f, hb);
                    bx = rc.left - 6.0f * s;
                };
                addRegBtn(56.0f * s, kActDeleteRegion, StrId::BtnDelete, false, palette::kDangerRose);
                addRegBtn(64.0f * s, kActCycleRegionStyle, StrId::BtnStyleNext, false, palette::kAccentViolet);
                addRegBtn(110.0f * s, kActToggleRegionClickThrough,
                          reg.clickThrough ? StrId::BtnClickThrough : StrId::BtnInteractive,
                          reg.clickThrough, palette::kAccentBlue);
            }
        }
    }
}

void MainWindow::RenderTabRulesProfiles(ID2D1RenderTarget* rt, D2D1_RECT_F area, float s) {
    Lang lang = CurrentLang();
    float w = area.right - area.left;
    float y = area.top;

    auto secFmt = engine_.CreateTextFormat(13.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    auto rowTitleFmt = engine_.CreateTextFormat(12.2f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    auto rowSubFmt = engine_.CreateTextFormat(10.8f * s, DWRITE_FONT_WEIGHT_REGULAR);
    auto txtBr = engine_.GetSolidBrush(rt, palette::kTextPrimary);
    auto subBr = engine_.GetSolidBrush(rt, palette::kTextSecondary);

    // 1. Profiles Bar (Kodlama / Toplantı / OBS)
    D2D1_RECT_F profCard = D2D1::RectF(area.left, y, area.right, y + 96.0f * s);
    DrawGlassCard(rt, engine_, profCard, 12.0f * s, palette::kBgCard, palette::kBorderSubtle, 1.0f);

    std::wstring pTitle = Tr(lang, StrId::ProfilesTitle);
    if (secFmt && txtBr) {
        rt->DrawTextW(pTitle.c_str(), static_cast<UINT32>(pTitle.size()), secFmt.Get(),
                      D2D1::RectF(profCard.left + 14.0f * s, profCard.top + 10.0f * s, profCard.right - 14.0f * s, profCard.top + 30.0f * s), txtBr.Get());
    }

    size_t pCount = std::min<size_t>(config_.profiles.size(), 4);
    float gap = 10.0f * s;
    float cardW = (w - 28.0f * s - gap * static_cast<float>(pCount > 0 ? pCount - 1 : 0)) / std::max<float>(1.0f, static_cast<float>(pCount));
    for (size_t i = 0; i < pCount; ++i) {
        const auto& p = config_.profiles[i];
        D2D1_RECT_F pr = D2D1::RectF(profCard.left + 14.0f * s + static_cast<float>(i) * (cardW + gap),
                                     profCard.top + 36.0f * s,
                                     profCard.left + 14.0f * s + static_cast<float>(i) * (cardW + gap) + cardW,
                                     profCard.bottom - 12.0f * s);
        uint64_t pKey = MakeItemKey(kActSelectProfile, static_cast<int>(i), p.id);
        int cIdx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({pr, kActSelectProfile, static_cast<int>(i), p.id, nullptr, pKey});
        bool active = (p.id == config_.activeProfileId);
        float hb = TrackHoverAnim(pKey, hoverItemIdx_ == cIdx || hoveredAnimKey_ == pKey);
        uint32_t pFill = active ? 0xFF182640 : LerpArgb(palette::kBgElevated, palette::kBgCardHover, hb);
        uint32_t pRim = active ? p.style.accentColor : LerpArgb(palette::kBorderSubtle, palette::kBorderStrong, hb);
        DrawGlassCard(rt, engine_, pr, 9.0f * s, pFill, pRim, active ? 1.5f : 1.0f);

        std::wstring pName = Utf8ToWide(p.name);
        if (rowTitleFmt && txtBr) {
            rt->DrawTextW(pName.c_str(), static_cast<UINT32>(pName.size()), rowTitleFmt.Get(),
                          D2D1::RectF(pr.left + 12.0f * s, pr.top + 6.0f * s, pr.right - 12.0f * s, pr.top + 24.0f * s), txtBr.Get());
        }
        std::wstring meta = std::to_wstring(p.rules.size()) +
                            (lang == Lang::TR ? L" kural  \u2022  " : L" rules  \u2022  ") +
                            Tr(lang, StyleNameId(p.style.style));
        if (rowSubFmt && subBr) {
            rt->DrawTextW(meta.c_str(), static_cast<UINT32>(meta.size()), rowSubFmt.Get(),
                          D2D1::RectF(pr.left + 12.0f * s, pr.top + 25.0f * s, pr.right - 12.0f * s, pr.bottom - 4.0f * s), subBr.Get());
        }
    }

    y = profCard.bottom + 14.0f * s;

    // 2. Automatic Shield Rules Card
    D2D1_RECT_F rulesCard = D2D1::RectF(area.left, y, area.right, area.bottom);
    DrawGlassCard(rt, engine_, rulesCard, 12.0f * s, palette::kBgElevated, palette::kBorderSubtle, 1.0f);

    std::wstring rTitle = Tr(lang, StrId::AutoRulesTitle);
    if (secFmt && txtBr) {
        rt->DrawTextW(rTitle.c_str(), static_cast<UINT32>(rTitle.size()), secFmt.Get(),
                      D2D1::RectF(rulesCard.left + 14.0f * s, rulesCard.top + 12.0f * s, rulesCard.left + 260.0f * s, rulesCard.top + 34.0f * s), txtBr.Get());
    }

    // Add Rule button
    D2D1_RECT_F rcAdd = D2D1::RectF(rulesCard.right - 126.0f * s, rulesCard.top + 9.0f * s, rulesCard.right - 12.0f * s, rulesCard.top + 37.0f * s);
    {
        uint64_t key = MakeItemKey(kActAddRule, -1);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({rcAdd, kActAddRule, -1, {}, nullptr, key});
        float hb = TrackHoverAnim(key, hoverItemIdx_ == idx || hoveredAnimKey_ == key);
        DrawPillButton(rt, engine_, rcAdd, Tr(lang, StrId::BtnAddRule), s, hoverItemIdx_ == idx, true, palette::kAccentBlue, true, 11.5f, hb);
    }

    // Auto-apply toggle row
    D2D1_RECT_F rcAutoTog = D2D1::RectF(rcAdd.left - 56.0f * s, rulesCard.top + 12.0f * s, rcAdd.left - 14.0f * s, rulesCard.top + 34.0f * s);
    {
        uint64_t key = MakeItemKey(kActToggleAutoApply, -1);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({rcAutoTog, kActToggleAutoApply, -1, {}, nullptr, key});
        float animPos = TrackToggleAnim(key, config_.autoApplyRules);
        DrawToggleSwitch(rt, engine_, rcAutoTog, config_.autoApplyRules, hoverItemIdx_ == idx, palette::kSuccessGreen, animPos);
    }
    std::wstring autoLbl = Tr(lang, StrId::AutoApplyToggle);
    auto rightSub = engine_.CreateTextFormat(11.0f * s, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_TRAILING);
    if (rightSub && subBr) {
        rt->DrawTextW(autoLbl.c_str(), static_cast<UINT32>(autoLbl.size()), rightSub.Get(),
                      D2D1::RectF(rulesCard.left + 250.0f * s, rulesCard.top + 12.0f * s, rcAutoTog.left - 10.0f * s, rulesCard.top + 34.0f * s), subBr.Get());
    }

    const auto& rules = config_.ActiveProfile().rules;
    D2D1_RECT_F ruleClip = D2D1::RectF(rulesCard.left + 12.0f * s, rulesCard.top + 48.0f * s, rulesCard.right - 12.0f * s, rulesCard.bottom - 10.0f * s);
    rcRuleListArea_ = ruleClip;
    float totalRulesH = static_cast<float>(rules.size()) * 54.0f * s;
    maxRulesScrollY_ = std::max(0.0f, totalRulesH - (ruleClip.bottom - ruleClip.top));
    rulesScrollY_ = std::clamp(rulesScrollY_, 0.0f, maxRulesScrollY_);

    {
        ScopedAxisClip ruleClipGuard(rt, ruleClip);
        if (rules.empty()) {
            std::wstring empty = Tr(lang, StrId::NoRulesYet);
            if (rowSubFmt && subBr) {
                rt->DrawTextW(empty.c_str(), static_cast<UINT32>(empty.size()), rowSubFmt.Get(),
                              D2D1::RectF(ruleClip.left + 4.0f * s, ruleClip.top + 8.0f * s, ruleClip.right - 4.0f * s, ruleClip.top + 34.0f * s), subBr.Get());
            }
        } else {
            float ry = ruleClip.top - rulesScrollY_;
            for (size_t i = 0; i < rules.size(); ++i) {
                const auto& r = rules[i];
                D2D1_RECT_F rr = D2D1::RectF(ruleClip.left, ry, ruleClip.right, ry + 48.0f * s);
                ry += 54.0f * s;
                if (rr.bottom < ruleClip.top || rr.top > ruleClip.bottom) continue;
                DrawGlassCard(rt, engine_, rr, 9.0f * s, palette::kBgCard, palette::kBorderSubtle, 1.0f);

                D2D1_RECT_F togRc = D2D1::RectF(rr.left + 12.0f * s, rr.top + 13.0f * s, rr.left + 52.0f * s, rr.top + 35.0f * s);
                uint64_t tKey = MakeItemKey(kActToggleRuleEnabled, static_cast<int>(i), r.id);
                int tIdx = static_cast<int>(clickItems_.size());
                clickItems_.push_back({togRc, kActToggleRuleEnabled, static_cast<int>(i), r.id, nullptr, tKey});
                float animPos = TrackToggleAnim(tKey, r.enabled);
                DrawToggleSwitch(rt, engine_, togRc, r.enabled, hoverItemIdx_ == tIdx, palette::kAccentBlue, animPos);

                std::wstring rn = Utf8ToWide(r.name);
                if (rowTitleFmt && txtBr) {
                    rt->DrawTextW(rn.c_str(), static_cast<UINT32>(rn.size()), rowTitleFmt.Get(),
                                  D2D1::RectF(togRc.right + 12.0f * s, rr.top + 5.0f * s, rr.right - 165.0f * s, rr.top + 24.0f * s), txtBr.Get());
                }
                std::wstring pat;
                if (!r.processPattern.empty()) pat += L"exe: " + Utf8ToWide(r.processPattern);
                if (!r.titlePattern.empty()) {
                    if (!pat.empty()) pat += L"   \u2022   ";
                    pat += L"title: " + Utf8ToWide(r.titlePattern);
                }
                if (!r.useDefaultStyle) {
                    pat += L"   \u2022   ";
                    pat += Tr(lang, StyleNameId(r.styleOverride));
                }
                if (rowSubFmt && subBr) {
                    rt->DrawTextW(pat.c_str(), static_cast<UINT32>(pat.size()), rowSubFmt.Get(),
                                  D2D1::RectF(togRc.right + 12.0f * s, rr.top + 24.0f * s, rr.right - 165.0f * s, rr.bottom - 5.0f * s), subBr.Get());
                }

                D2D1_RECT_F rcDel = D2D1::RectF(rr.right - 68.0f * s, rr.top + 10.0f * s, rr.right - 10.0f * s, rr.bottom - 10.0f * s);
                D2D1_RECT_F rcEd  = D2D1::RectF(rcDel.left - 76.0f * s, rr.top + 10.0f * s, rcDel.left - 8.0f * s, rr.bottom - 10.0f * s);
                uint64_t eKey = MakeItemKey(kActEditRule, static_cast<int>(i), r.id);
                int eIdx = static_cast<int>(clickItems_.size());
                clickItems_.push_back({rcEd, kActEditRule, static_cast<int>(i), r.id, nullptr, eKey});
                uint64_t dKey = MakeItemKey(kActDeleteRule, static_cast<int>(i), r.id);
                int dIdx = static_cast<int>(clickItems_.size());
                clickItems_.push_back({rcDel, kActDeleteRule, static_cast<int>(i), r.id, nullptr, dKey});

                float eHb = TrackHoverAnim(eKey, hoverItemIdx_ == eIdx || hoveredAnimKey_ == eKey);
                float dHb = TrackHoverAnim(dKey, hoverItemIdx_ == dIdx || hoveredAnimKey_ == dKey);
                DrawPillButton(rt, engine_, rcEd, Tr(lang, StrId::BtnEdit), s, hoverItemIdx_ == eIdx, false, palette::kAccentBlue, false, 11.0f, eHb);
                DrawPillButton(rt, engine_, rcDel, Tr(lang, StrId::BtnDelete), s, hoverItemIdx_ == dIdx, false, palette::kDangerRose, false, 11.0f, dHb);
            }
        }
    }
}

void MainWindow::RenderTabAppearance(ID2D1RenderTarget* rt, D2D1_RECT_F area, float s) {
    Lang lang = CurrentLang();
    auto& st = config_.ActiveProfile().style;
    float w = area.right - area.left;

    auto secFmt = engine_.CreateTextFormat(13.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    auto lblFmt = engine_.CreateTextFormat(11.8f * s, DWRITE_FONT_WEIGHT_MEDIUM);
    auto valFmt = engine_.CreateTextFormat(11.8f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
    auto txtBr = engine_.GetSolidBrush(rt, palette::kTextPrimary);
    auto subBr = engine_.GetSolidBrush(rt, palette::kTextSecondary);

    // Top row: 4 Visual Style Thumbnail Cards
    float topH = 122.0f * s;
    D2D1_RECT_F stylesCard = D2D1::RectF(area.left, area.top, area.right, area.top + topH);
    DrawGlassCard(rt, engine_, stylesCard, 12.0f * s, palette::kBgElevated, palette::kBorderSubtle, 1.0f);

    std::wstring stTitle = Tr(lang, StrId::StylesTitle);
    if (secFmt && txtBr) {
        rt->DrawTextW(stTitle.c_str(), static_cast<UINT32>(stTitle.size()), secFmt.Get(),
                      D2D1::RectF(stylesCard.left + 14.0f * s, stylesCard.top + 8.0f * s, stylesCard.right - 14.0f * s, stylesCard.top + 28.0f * s), txtBr.Get());
    }

    float gap = 10.0f * s;
    float tileW = (w - 28.0f * s - gap * 3.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        VeilStyle vs = static_cast<VeilStyle>(i);
        D2D1_RECT_F tr = D2D1::RectF(stylesCard.left + 14.0f * s + i * (tileW + gap),
                                     stylesCard.top + 34.0f * s,
                                     stylesCard.left + 14.0f * s + i * (tileW + gap) + tileW,
                                     stylesCard.bottom - 12.0f * s);
        uint64_t key = MakeItemKey(kActSelectStyle, i);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({tr, kActSelectStyle, i, {}, nullptr, key});

        bool selected = (st.style == vs);
        float hb = TrackHoverAnim(key, hoverItemIdx_ == idx || hoveredAnimKey_ == key);
        StyleSettings thumbStyle = st;
        thumbStyle.style = vs;
        thumbStyle.showBadge = false;
        thumbStyle.cornerRadius = 8.0f;

        D2D1_RECT_F previewBox = D2D1::RectF(tr.left + 6.0f * s, tr.top + 6.0f * s, tr.right - 6.0f * s, tr.bottom - 26.0f * s);
        uint32_t cardFill = selected ? 0xFF192740 : LerpArgb(palette::kBgCard, palette::kBgCardHover, hb);
        uint32_t cardRim = selected ? palette::kAccentBlue : LerpArgb(palette::kBorderSubtle, palette::kBorderStrong, hb);
        DrawGlassCard(rt, engine_, tr, 10.0f * s, cardFill, cardRim, selected ? 1.8f : 1.0f);
        DrawVeilSurface(rt, engine_, previewBox, thumbStyle, L"", s * 0.8f, 1.0f, false, L"", false);

        auto tFmt = engine_.CreateTextFormat(10.8f * s, selected ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM,
                                             DWRITE_TEXT_ALIGNMENT_CENTER);
        std::wstring sName = Tr(lang, StyleNameId(vs));
        if (tFmt && txtBr) {
            rt->DrawTextW(sName.c_str(), static_cast<UINT32>(sName.size()), tFmt.Get(),
                          D2D1::RectF(tr.left + 4.0f * s, tr.bottom - 24.0f * s, tr.right - 4.0f * s, tr.bottom - 4.0f * s), txtBr.Get());
        }
    }

    // Bottom split: Left = Controls, Right = Live Preview
    float splitY = stylesCard.bottom + 14.0f * s;
    float leftW = (w - 14.0f * s) * 0.50f;
    D2D1_RECT_F ctrlCard = D2D1::RectF(area.left, splitY, area.left + leftW, area.bottom);
    D2D1_RECT_F prevCard = D2D1::RectF(ctrlCard.right + 14.0f * s, splitY, area.right, area.bottom);

    DrawGlassCard(rt, engine_, ctrlCard, 12.0f * s, palette::kBgElevated, palette::kBorderSubtle, 1.0f);
    DrawGlassCard(rt, engine_, prevCard, 12.0f * s, palette::kBgElevated, palette::kBorderSubtle, 1.0f);

    // Controls inside left card
    float pad = 16.0f * s;
    float cy = ctrlCard.top + 14.0f * s;
    float cw = (ctrlCard.right - ctrlCard.left) - pad * 2.0f;

    // Opacity slider
    {
        wchar_t buf[32];
        std::swprintf(buf, 32, L"%d%%", static_cast<int>(std::lround(st.opacity * 100.0f)));
        std::wstring l = Tr(lang, StrId::OpacityLabel);
        if (lblFmt && subBr) rt->DrawTextW(l.c_str(), static_cast<UINT32>(l.size()), lblFmt.Get(), D2D1::RectF(ctrlCard.left + pad, cy, ctrlCard.right - pad - 60.0f * s, cy + 20.0f * s), subBr.Get());
        if (valFmt && txtBr) rt->DrawTextW(buf, static_cast<UINT32>(std::wcslen(buf)), valFmt.Get(), D2D1::RectF(ctrlCard.right - pad - 64.0f * s, cy, ctrlCard.right - pad, cy + 20.0f * s), txtBr.Get());
        cy += 22.0f * s;
        rcOpacitySlider_ = D2D1::RectF(ctrlCard.left + pad, cy, ctrlCard.right - pad, cy + 22.0f * s);
        float norm = (st.opacity - 0.15f) / 0.85f;
        DrawSliderBar(rt, engine_, rcOpacitySlider_, norm, activeSliderDrag_ == 1, st.accentColor);
        cy += 34.0f * s;
    }

    // Corner radius slider
    {
        wchar_t buf[32];
        std::swprintf(buf, 32, L"%d px", static_cast<int>(std::lround(st.cornerRadius)));
        std::wstring l = Tr(lang, StrId::CornerRadiusLabel);
        if (lblFmt && subBr) rt->DrawTextW(l.c_str(), static_cast<UINT32>(l.size()), lblFmt.Get(), D2D1::RectF(ctrlCard.left + pad, cy, ctrlCard.right - pad - 60.0f * s, cy + 20.0f * s), subBr.Get());
        if (valFmt && txtBr) rt->DrawTextW(buf, static_cast<UINT32>(std::wcslen(buf)), valFmt.Get(), D2D1::RectF(ctrlCard.right - pad - 64.0f * s, cy, ctrlCard.right - pad, cy + 20.0f * s), txtBr.Get());
        cy += 22.0f * s;
        rcRadiusSlider_ = D2D1::RectF(ctrlCard.left + pad, cy, ctrlCard.right - pad, cy + 22.0f * s);
        DrawSliderBar(rt, engine_, rcRadiusSlider_, st.cornerRadius / 32.0f, activeSliderDrag_ == 2, st.accentColor);
        cy += 36.0f * s;
    }

    // Primary & Accent color pickers
    auto drawColorRow = [&](StrId lblId, uint32_t color, int action) {
        std::wstring l = Tr(lang, lblId);
        if (lblFmt && txtBr) {
            rt->DrawTextW(l.c_str(), static_cast<UINT32>(l.size()), lblFmt.Get(),
                          D2D1::RectF(ctrlCard.left + pad, cy, ctrlCard.right - pad - 150.0f * s, cy + 30.0f * s), txtBr.Get());
        }
        D2D1_RECT_F sw = D2D1::RectF(ctrlCard.right - pad - 144.0f * s, cy + 3.0f * s, ctrlCard.right - pad - 102.0f * s, cy + 27.0f * s);
        DrawGlassCard(rt, engine_, sw, 6.0f * s, color, palette::kBorderStrong, 1.2f);
        D2D1_RECT_F btn = D2D1::RectF(ctrlCard.right - pad - 94.0f * s, cy, ctrlCard.right - pad, cy + 30.0f * s);
        uint64_t key = MakeItemKey(action, -1);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({btn, action, -1, {}, nullptr, key});
        float hb = TrackHoverAnim(key, hoverItemIdx_ == idx || hoveredAnimKey_ == key);
        DrawPillButton(rt, engine_, btn, Tr(lang, StrId::BtnPickColor), s, hoverItemIdx_ == idx, false, palette::kAccentBlue, false, 11.0f, hb);
        cy += 38.0f * s;
    };
    drawColorRow(StrId::PrimaryColorLabel, st.primaryColor, kActPickPrimaryColor);
    drawColorRow(StrId::AccentColorLabel, st.accentColor, kActPickAccentColor);

    // Custom Veil Label D2DTextBox
    {
        std::wstring l = Tr(lang, StrId::CustomLabelTitle);
        if (lblFmt && subBr) {
            rt->DrawTextW(l.c_str(), static_cast<UINT32>(l.size()), lblFmt.Get(),
                          D2D1::RectF(ctrlCard.left + pad, cy, ctrlCard.left + pad + cw, cy + 18.0f * s), subBr.Get());
        }
        cy += 22.0f * s;
        customLabelBox_.placeholder = Tr(lang, StrId::OverlayDefaultBadge);
        customLabelBox_.bounds = D2D1::RectF(ctrlCard.left + pad, cy, ctrlCard.right - pad, cy + 32.0f * s);
        customLabelBox_.Draw(rt, engine_, s, caretVisible_);
        cy += 42.0f * s;
    }

    // Show Badge toggle
    {
        std::wstring l = Tr(lang, StrId::ShowBadgeToggle);
        if (lblFmt && txtBr) {
            rt->DrawTextW(l.c_str(), static_cast<UINT32>(l.size()), lblFmt.Get(),
                          D2D1::RectF(ctrlCard.left + pad, cy, ctrlCard.right - pad - 56.0f * s, cy + 24.0f * s), txtBr.Get());
        }
        D2D1_RECT_F tog = D2D1::RectF(ctrlCard.right - pad - 44.0f * s, cy + 1.0f * s, ctrlCard.right - pad, cy + 23.0f * s);
        uint64_t key = MakeItemKey(kActToggleShowBadge, -1);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({tog, kActToggleShowBadge, -1, {}, nullptr, key});
        float animPos = TrackToggleAnim(key, st.showBadge);
        DrawToggleSwitch(rt, engine_, tog, st.showBadge, hoverItemIdx_ == idx, st.accentColor, animPos);
    }

    // Right card: Interactive Live Preview over mock sensitive content (so opacity & frosting are clearly visible!)
    std::wstring pHead = Tr(lang, StrId::LivePreviewTitle);
    if (secFmt && txtBr) {
        rt->DrawTextW(pHead.c_str(), static_cast<UINT32>(pHead.size()), secFmt.Get(),
                      D2D1::RectF(prevCard.left + 16.0f * s, prevCard.top + 12.0f * s, prevCard.right - 16.0f * s, prevCard.top + 34.0f * s), txtBr.Get());
    }

    D2D1_RECT_F stage = D2D1::RectF(prevCard.left + 16.0f * s, prevCard.top + 42.0f * s, prevCard.right - 16.0f * s, prevCard.bottom - 16.0f * s);
    DrawGlassCard(rt, engine_, stage, 10.0f * s, 0xFF0E1525, palette::kBorderSubtle, 1.0f);

    // Simulated sensitive code lines underneath the veil preview so opacity slider visibly reveals/hides them!
    {
        ScopedAxisClip clip(rt, stage);
        auto mono = engine_.CreateTextFormat(11.0f * s, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
        auto codeBr = engine_.GetSolidBrush(rt, 0xFF475569);
        auto keyBr = engine_.GetSolidBrush(rt, 0xFF38BDF8);
        const wchar_t* lines[7] = {
            L"API_SECRET_KEY=sk_live_9f83a7c1e2b4d608",
            L"DATABASE_URL=postgres://admin:••••@db.internal",
            L"DISCORD_WEBHOOK=https://discord.com/api/...",
            L"STRIPE_TOKEN=rk_live_51N9x8Q2mV0p...",
            L"PRIVATE_DM: \"Hey, here is the staging password\"",
            L"JWT_SIGNING_SECRET=eyJhbGciOiJIUzI1NiJ9...",
            L"AWS_ACCESS_KEY_ID=AKIAIOSFODNN7EXAMPLE"
        };
        float ly = stage.top + 18.0f * s;
        for (int i = 0; i < 7 && ly + 22.0f * s < stage.bottom; ++i) {
            if (mono && (i % 2 == 0 ? keyBr : codeBr)) {
                rt->DrawTextW(lines[i], static_cast<UINT32>(std::wcslen(lines[i])), mono.Get(),
                              D2D1::RectF(stage.left + 16.0f * s, ly, stage.right - 16.0f * s, ly + 22.0f * s),
                              (i % 2 == 0) ? keyBr.Get() : codeBr.Get());
            }
            ly += 28.0f * s;
        }

        // Actual live Veil Surface rendered over the stage!
        D2D1_RECT_F veilRc = D2D1::RectF(stage.left + 14.0f * s, stage.top + 14.0f * s, stage.right - 14.0f * s, stage.bottom - 14.0f * s);
        std::wstring badge = !st.customLabel.empty() ? Utf8ToWide(st.customLabel) : std::wstring(Tr(lang, StrId::OverlayDefaultBadge));
        DrawVeilSurface(rt, engine_, veilRc, st, badge, s, 1.0f, false, L"", false);
    }
}

void MainWindow::RenderTabShortcuts(ID2D1RenderTarget* rt, D2D1_RECT_F area, float s) {
    Lang lang = CurrentLang();
    float y = area.top;

    auto secFmt = engine_.CreateTextFormat(13.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    auto lblFmt = engine_.CreateTextFormat(12.0f * s, DWRITE_FONT_WEIGHT_MEDIUM);
    auto subFmt = engine_.CreateTextFormat(10.5f * s, DWRITE_FONT_WEIGHT_REGULAR);
    auto txtBr = engine_.GetSolidBrush(rt, palette::kTextPrimary);
    auto subBr = engine_.GetSolidBrush(rt, palette::kTextSecondary);
    auto warnBr = engine_.GetSolidBrush(rt, palette::kWarningAmber);

    // 1. 5 Global Hotkeys Card
    float hkCardH = 266.0f * s;
    D2D1_RECT_F hkCard = D2D1::RectF(area.left, y, area.right, y + hkCardH);
    DrawGlassCard(rt, engine_, hkCard, 12.0f * s, palette::kBgElevated, palette::kBorderSubtle, 1.0f);

    std::wstring hkTitle = Tr(lang, StrId::HotkeysTitle);
    if (secFmt && txtBr) {
        rt->DrawTextW(hkTitle.c_str(), static_cast<UINT32>(hkTitle.size()), secFmt.Get(),
                      D2D1::RectF(hkCard.left + 16.0f * s, hkCard.top + 10.0f * s, hkCard.right - 180.0f * s, hkCard.top + 34.0f * s), txtBr.Get());
    }
    D2D1_RECT_F rcReset = D2D1::RectF(hkCard.right - 156.0f * s, hkCard.top + 8.0f * s, hkCard.right - 14.0f * s, hkCard.top + 34.0f * s);
    {
        uint64_t key = MakeItemKey(kActResetHotkeys, -1);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({rcReset, kActResetHotkeys, -1, {}, nullptr, key});
        float hb = TrackHoverAnim(key, hoverItemIdx_ == idx || hoveredAnimKey_ == key);
        DrawPillButton(rt, engine_, rcReset, Tr(lang, StrId::BtnResetHotkeys), s, hoverItemIdx_ == idx, false, palette::kAccentBlue, false, 10.8f, hb);
    }

    struct HkRow {
        HotkeyId id;
        StrId label;
        const std::string* value;
    };
    HkRow rows[5] = {
        {HotkeyId::PanicToggle,        StrId::HkPanic,        &config_.hotkeys.panicToggle},
        {HotkeyId::RegionSnip,         StrId::HkRegionSnip,   &config_.hotkeys.regionSnip},
        {HotkeyId::WindowPicker,       StrId::HkWindowPicker, &config_.hotkeys.windowPicker},
        {HotkeyId::PeekHold,           StrId::HkPeekHold,     &config_.hotkeys.peekHold},
        {HotkeyId::DesktopIconsToggle, StrId::HkDesktopIcons, &config_.hotkeys.desktopIconsToggle}
    };

    float ry = hkCard.top + 44.0f * s;
    for (int i = 0; i < 5; ++i) {
        D2D1_RECT_F rr = D2D1::RectF(hkCard.left + 14.0f * s, ry, hkCard.right - 14.0f * s, ry + 38.0f * s);
        DrawGlassCard(rt, engine_, rr, 8.0f * s, palette::kBgCard, palette::kBorderSubtle, 1.0f);

        std::wstring l = Tr(lang, rows[i].label);
        if (lblFmt && txtBr) {
            rt->DrawTextW(l.c_str(), static_cast<UINT32>(l.size()), lblFmt.Get(),
                          D2D1::RectF(rr.left + 12.0f * s, rr.top, rr.right - 250.0f * s, rr.bottom), txtBr.Get());
        }

        if (hotkeys_.HasConflict(rows[i].id) && recordingHotkeySlot_ != static_cast<int>(rows[i].id)) {
            std::wstring cf = Tr(lang, StrId::HkConflict);
            if (subFmt && warnBr) {
                rt->DrawTextW(cf.c_str(), static_cast<UINT32>(cf.size()), subFmt.Get(),
                              D2D1::RectF(rr.right - 255.0f * s, rr.top, rr.right - 196.0f * s, rr.bottom), warnBr.Get());
            }
        }

        bool recording = (recordingHotkeySlot_ == static_cast<int>(rows[i].id));
        D2D1_RECT_F kBtn = D2D1::RectF(rr.right - 190.0f * s, rr.top + 5.0f * s, rr.right - 10.0f * s, rr.bottom - 5.0f * s);
        uint64_t key = MakeItemKey(kActRecordHotkey, static_cast<int>(rows[i].id));
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({kBtn, kActRecordHotkey, static_cast<int>(rows[i].id), {}, nullptr, key});
        float hb = TrackHoverAnim(key, hoverItemIdx_ == idx || hoveredAnimKey_ == key);
        std::wstring kText = recording ? std::wstring(Tr(lang, StrId::HkPressKeys)) : Utf8ToWide(*rows[i].value);
        DrawPillButton(rt, engine_, kBtn, kText, s, hoverItemIdx_ == idx, recording,
                       recording ? palette::kWarningAmber : palette::kAccentBlue, recording, 11.0f, hb);
        ry += 43.0f * s;
    }

    y = hkCard.bottom + 14.0f * s;

    // 2. Presentation Mode & Capture Stealth Card
    D2D1_RECT_F presCard = D2D1::RectF(area.left, y, area.right, area.bottom);
    DrawGlassCard(rt, engine_, presCard, 12.0f * s, palette::kBgElevated, palette::kBorderSubtle, 1.0f);

    std::wstring prTitle = Tr(lang, StrId::PresentationTitle);
    if (secFmt && txtBr) {
        rt->DrawTextW(prTitle.c_str(), static_cast<UINT32>(prTitle.size()), secFmt.Get(),
                      D2D1::RectF(presCard.left + 16.0f * s, presCard.top + 10.0f * s, presCard.right - 16.0f * s, presCard.top + 34.0f * s), txtBr.Get());
    }

    float py = presCard.top + 42.0f * s;
    auto drawToggleRow = [&](StrId titleId, StrId noteId, bool state, int action, uint32_t acc) {
        float rowH = (noteId != StrId::Count) ? 46.0f * s : 36.0f * s;
        if (py + rowH > presCard.bottom - 6.0f * s) return;
        D2D1_RECT_F rr = D2D1::RectF(presCard.left + 14.0f * s, py, presCard.right - 14.0f * s, py + rowH);
        DrawGlassCard(rt, engine_, rr, 8.0f * s, palette::kBgCard, palette::kBorderSubtle, 1.0f);

        std::wstring l = Tr(lang, titleId);
        if (lblFmt && txtBr) {
            rt->DrawTextW(l.c_str(), static_cast<UINT32>(l.size()), lblFmt.Get(),
                          D2D1::RectF(rr.left + 12.0f * s, rr.top + (noteId != StrId::Count ? 4.0f * s : 0.0f),
                                      rr.right - 68.0f * s, noteId != StrId::Count ? rr.top + 24.0f * s : rr.bottom),
                          txtBr.Get());
        }
        if (noteId != StrId::Count && subFmt && subBr) {
            std::wstring n = Tr(lang, noteId);
            rt->DrawTextW(n.c_str(), static_cast<UINT32>(n.size()), subFmt.Get(),
                          D2D1::RectF(rr.left + 12.0f * s, rr.top + 23.0f * s, rr.right - 68.0f * s, rr.bottom - 4.0f * s), subBr.Get());
        }

        D2D1_RECT_F tog = D2D1::RectF(rr.right - 56.0f * s, (rr.top + rr.bottom) * 0.5f - 11.0f * s,
                                      rr.right - 12.0f * s, (rr.top + rr.bottom) * 0.5f + 11.0f * s);
        uint64_t key = MakeItemKey(action, -1);
        int idx = static_cast<int>(clickItems_.size());
        clickItems_.push_back({tog, action, -1, {}, nullptr, key});
        float animPos = TrackToggleAnim(key, state);
        DrawToggleSwitch(rt, engine_, tog, state, hoverItemIdx_ == idx, acc, animPos);
        py += rowH + 8.0f * s;
    };

    drawToggleRow(StrId::ToggleHideDesktopIcons, StrId::DesktopRecoveryNote, config_.desktopIconsHidden, kActToggleDesktopIcons, palette::kSuccessGreen);
    drawToggleRow(StrId::ToggleFloatingPill, StrId::Count, config_.floatingPillVisible, kActToggleFloatingPill, palette::kAccentBlue);
    drawToggleRow(StrId::ToggleExcludeCapture, StrId::Count, config_.excludeFromCapture, kActToggleExcludeCapture, palette::kAccentViolet);
    drawToggleRow(StrId::ToggleStartMinimized, StrId::Count, config_.startMinimized, kActToggleStartMinimized, palette::kAccentBlue);
}

// ============================================================================
// Animated Spotlight Guided Tour (Oval Cutout + Marching Dashed Arrow - - ->)
// ============================================================================

void MainWindow::RenderSpotlightTour(ID2D1RenderTarget* rt, float fw, float fh, float s) {
    if (!engine_.D2DFactory()) return;
    Lang lang = CurrentLang();
    int step = std::clamp(tourStep_, 0, 4);
    D2D1_RECT_F target = tourTargetRects_[step];
    if (target.right <= target.left || target.bottom <= target.top) {
        target = D2D1::RectF(fw * 0.35f, fh * 0.35f, fw * 0.65f, fh * 0.55f);
    }

    float targetCx = (target.left + target.right) * 0.5f;
    float targetCy = (target.top + target.bottom) * 0.5f;
    float pulse = 1.0f + 0.035f * std::sin(tourPulseRad_);
    float targetRx = std::min(fw * 0.28f, std::max(38.0f * s, (target.right - target.left) * 0.56f));
    float targetRy = std::min(fh * 0.22f, std::max(24.0f * s, (target.bottom - target.top) * 0.68f));
    targetCx = std::clamp(targetCx, targetRx + 14.0f * s, fw - targetRx - 14.0f * s);
    targetCy = std::clamp(targetCy, targetRy + 14.0f * s, fh - targetRy - 14.0f * s);

    float cardW = 360.0f * s;
    float cardH = 176.0f * s;
    float targetCardX = (targetCx < fw * 0.5f) ? std::min(fw - cardW - 28.0f * s, targetCx + targetRx + 58.0f * s)
                                               : std::max(28.0f * s, targetCx - targetRx - cardW - 58.0f * s);
    float targetCardY = (targetCy < fh * 0.5f) ? std::min(fh - cardH - 28.0f * s, targetCy + targetRy + 46.0f * s)
                                               : std::max(72.0f * s, targetCy - targetRy - cardH - 36.0f * s);

    if (!tourPosInit_) {
        animTourCx_ = targetCx;
        animTourCy_ = targetCy;
        animTourRx_ = targetRx;
        animTourRy_ = targetRy;
        animTourCardX_ = targetCardX;
        animTourCardY_ = targetCardY;
        tourPosInit_ = true;
    } else if (pendingTourDt_ > 0.0f) {
        float tdt = pendingTourDt_;
        pendingTourDt_ = 0.0f;
        SmoothToward(animTourCx_, targetCx, tdt, 14.0f, 0.2f);
        SmoothToward(animTourCy_, targetCy, tdt, 14.0f, 0.2f);
        SmoothToward(animTourRx_, targetRx, tdt, 14.0f, 0.2f);
        SmoothToward(animTourRy_, targetRy, tdt, 14.0f, 0.2f);
        SmoothToward(animTourCardX_, targetCardX, tdt, 14.0f, 0.2f);
        SmoothToward(animTourCardY_, targetCardY, tdt, 14.0f, 0.2f);
    }

    float cx = animTourCx_;
    float cy = animTourCy_;
    float rx = animTourRx_ * pulse;
    float ry = animTourRy_ * pulse;
    float cardX = animTourCardX_;
    float cardY = animTourCardY_;

    // 1. Dark Scrim with True Oval Cutout (ID2D1PathGeometry EXCLUDE)
    ComPtr<ID2D1RectangleGeometry> fullGeom;
    ComPtr<ID2D1EllipseGeometry> ovalGeom;
    ComPtr<ID2D1PathGeometry> cutoutGeom;
    if (SUCCEEDED(engine_.D2DFactory()->CreateRectangleGeometry(D2D1::RectF(0, 0, fw, fh), fullGeom.Put())) &&
        SUCCEEDED(engine_.D2DFactory()->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), ovalGeom.Put())) &&
        SUCCEEDED(engine_.D2DFactory()->CreatePathGeometry(cutoutGeom.Put()))) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(cutoutGeom->Open(sink.Put()))) {
            fullGeom->CombineWithGeometry(ovalGeom.Get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, sink.Get());
            sink->Close();
        }
        auto scrim = engine_.GetSolidBrush(rt, D2D1::ColorF(0.02f, 0.04f, 0.08f, 0.72f));
        if (scrim) rt->FillGeometry(cutoutGeom.Get(), scrim.Get());
    }

    // Glowing luminous oval ring
    auto haloBr = engine_.GetSolidBrush(rt, 0x455EA8FF);
    auto ringBr = engine_.GetSolidBrush(rt, palette::kAccentBlue);
    if (haloBr) rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx + 4.0f * s, ry + 4.0f * s), haloBr.Get(), 6.0f * s);
    if (ringBr) rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), ringBr.Get(), 2.2f * s);

    // 2. Floating Glass Tooltip Card smoothly positioned away from oval
    D2D1_RECT_F card = D2D1::RectF(cardX, cardY, cardX + cardW, cardY + cardH);

    // 3. Animated Marching-Ants Dashed Curved Arrow (- - ->) from Card to Oval Edge
    D2D1_POINT_2F startPt = D2D1::Point2F((card.left + card.right) * 0.5f,
                                          (cy < card.top) ? card.top : ((cy > card.bottom) ? card.bottom : (card.top + card.bottom) * 0.5f));
    if (cx < card.left - 12.0f * s) startPt = D2D1::Point2F(card.left, (card.top + card.bottom) * 0.5f);
    else if (cx > card.right + 12.0f * s) startPt = D2D1::Point2F(card.right, (card.top + card.bottom) * 0.5f);

    float dx = cx - startPt.x;
    float dy = cy - startPt.y;
    float angle = std::atan2(dy, dx);
    // Point on ellipse boundary facing the tooltip card
    D2D1_POINT_2F endPt = D2D1::Point2F(cx - std::cos(angle) * (rx + 8.0f * s),
                                        cy - std::sin(angle) * (ry + 8.0f * s));
    D2D1_POINT_2F ctrlPt = D2D1::Point2F((startPt.x + endPt.x) * 0.5f - (endPt.y - startPt.y) * 0.18f,
                                         (startPt.y + endPt.y) * 0.5f + (endPt.x - startPt.x) * 0.18f);

    ComPtr<ID2D1PathGeometry> arrowPath;
    if (SUCCEEDED(engine_.D2DFactory()->CreatePathGeometry(arrowPath.Put()))) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(arrowPath->Open(sink.Put()))) {
            sink->BeginFigure(startPt, D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(ctrlPt, endPt));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
        }

        float dashes[2] = {5.0f, 4.0f};
        D2D1_STROKE_STYLE_PROPERTIES ssp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_CUSTOM, -tourDashOffset_);
        ComPtr<ID2D1StrokeStyle> dashStyle;
        engine_.D2DFactory()->CreateStrokeStyle(ssp, dashes, 2, dashStyle.Put());
        if (ringBr && dashStyle) {
            rt->DrawGeometry(arrowPath.Get(), ringBr.Get(), 2.6f * s, dashStyle.Get());
        }

        // Arrowhead tangent from quadratic control point -> endPt
        float tipAng = std::atan2(endPt.y - ctrlPt.y, endPt.x - ctrlPt.x);
        float headLen = 11.0f * s;
        D2D1_POINT_2F w1 = D2D1::Point2F(endPt.x - headLen * std::cos(tipAng - 0.52f),
                                         endPt.y - headLen * std::sin(tipAng - 0.52f));
        D2D1_POINT_2F w2 = D2D1::Point2F(endPt.x - headLen * std::cos(tipAng + 0.52f),
                                         endPt.y - headLen * std::sin(tipAng + 0.52f));
        if (ringBr) {
            rt->DrawLine(w1, endPt, ringBr.Get(), 2.6f * s);
            rt->DrawLine(w2, endPt, ringBr.Get(), 2.6f * s);
        }
    }

    // 4. Floating Glass Tooltip Card Content
    DrawGlassCard(rt, engine_, card, 14.0f * s, 0xF5111827, palette::kAccentBlue, 1.5f);

    const StrId titles[5] = {
        StrId::TourStep1Title, StrId::TourStep2Title, StrId::TourStep3Title,
        StrId::TourStep4Title, StrId::TourStep5Title
    };
    const StrId bodies[5] = {
        StrId::TourStep1Body, StrId::TourStep2Body, StrId::TourStep3Body,
        StrId::TourStep4Body, StrId::TourStep5Body
    };

    auto tFmt = engine_.CreateTextFormat(14.5f * s, DWRITE_FONT_WEIGHT_BOLD);
    auto bFmt = engine_.CreateTextFormat(11.8f * s, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, false, true);
    auto tBr = engine_.GetSolidBrush(rt, palette::kTextPrimary);
    auto bBr = engine_.GetSolidBrush(rt, palette::kTextSecondary);
    auto dotOffBr = engine_.GetSolidBrush(rt, 0xFF334155);

    float pad = 18.0f * s;
    std::wstring stepTitle = Tr(lang, titles[step]);
    std::wstring stepBody = Tr(lang, bodies[step]);
    if (tFmt && tBr) {
        rt->DrawTextW(stepTitle.c_str(), static_cast<UINT32>(stepTitle.size()), tFmt.Get(),
                      D2D1::RectF(card.left + pad, card.top + 14.0f * s, card.right - pad, card.top + 38.0f * s), tBr.Get());
    }
    if (bFmt && bBr) {
        rt->DrawTextW(stepBody.c_str(), static_cast<UINT32>(stepBody.size()), bFmt.Get(),
                      D2D1::RectF(card.left + pad, card.top + 44.0f * s, card.right - pad, card.bottom - 52.0f * s), bBr.Get());
    }

    // Pagination dots + Back / Next / Skip buttons
    float by = card.bottom - 40.0f * s;
    for (int i = 0; i < 5; ++i) {
        float dotX = card.left + pad + i * 13.0f * s;
        float dotY = by + 13.0f * s;
        ID2D1SolidColorBrush* db = (i == step) ? ringBr.Get() : dotOffBr.Get();
        if (db) rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), i == step ? 4.2f * s : 3.0f * s, i == step ? 4.2f * s : 3.0f * s), db);
    }

    float btnH = 28.0f * s;
    rcTourNext_ = D2D1::RectF(card.right - pad - 82.0f * s, by, card.right - pad, by + btnH);
    if (step > 0) {
        rcTourPrev_ = D2D1::RectF(rcTourNext_.left - 74.0f * s, by, rcTourNext_.left - 6.0f * s, by + btnH);
        rcTourSkip_ = D2D1::RectF(rcTourPrev_.left - 58.0f * s, by, rcTourPrev_.left - 6.0f * s, by + btnH);
    } else {
        rcTourPrev_ = {};
        rcTourSkip_ = D2D1::RectF(rcTourNext_.left - 58.0f * s, by, rcTourNext_.left - 6.0f * s, by + btnH);
    }

    DrawPillButton(rt, engine_, rcTourSkip_, Tr(lang, StrId::TourSkip), s, hoverTourBtn_ == 1, false, palette::kTextSecondary, false, 10.5f, tourBtnHover_[0]);
    if (step > 0) {
        DrawPillButton(rt, engine_, rcTourPrev_, Tr(lang, StrId::TourBack), s, hoverTourBtn_ == 2, false, palette::kAccentBlue, false, 10.5f, tourBtnHover_[1]);
    }
    DrawPillButton(rt, engine_, rcTourNext_, Tr(lang, step == 4 ? StrId::TourFinish : StrId::TourNext), s,
                   hoverTourBtn_ == 3, true, palette::kAccentBlue, true, 10.5f, tourBtnHover_[2]);
}

// ============================================================================
// Input Handling
// ============================================================================

void MainWindow::UpdateHover(float x, float y) {
    if (tourActive_) {
        if (PtInRectF(rcTourSkip_, x, y)) hoverTourBtn_ = 1;
        else if (tourStep_ > 0 && PtInRectF(rcTourPrev_, x, y)) hoverTourBtn_ = 2;
        else if (PtInRectF(rcTourNext_, x, y)) hoverTourBtn_ = 3;
        else hoverTourBtn_ = 0;
        return;
    }

    int prev = hoverItemIdx_;
    uint64_t prevKey = hoveredAnimKey_;
    hoverItemIdx_ = -1;
    hoveredAnimKey_ = 0;
    for (int i = static_cast<int>(clickItems_.size()) - 1; i >= 0; --i) {
        if (PtInRectF(clickItems_[static_cast<size_t>(i)].rect, x, y)) {
            hoverItemIdx_ = i;
            hoveredAnimKey_ = clickItems_[static_cast<size_t>(i)].animKey;
            break;
        }
    }
    if (hoverItemIdx_ != prev || hoveredAnimKey_ != prevKey) {
        for (auto& kv : hoverAnims_) {
            kv.second.target = (kv.first == hoveredAnimKey_) ? 1.0f : 0.0f;
        }
        if (hoveredAnimKey_ != 0 && hoverAnims_.find(hoveredAnimKey_) == hoverAnims_.end()) {
            hoverAnims_[hoveredAnimKey_] = {0.0f, 1.0f};
        }
        EnsureUiAnimRunning();
    }
}

void MainWindow::HandleSliderDrag(float x) {
    auto& st = config_.ActiveProfile().style;
    if (activeSliderDrag_ == 1) {
        float w = std::max(1.0f, rcOpacitySlider_.right - rcOpacitySlider_.left);
        float t = std::clamp((x - rcOpacitySlider_.left) / w, 0.0f, 1.0f);
        st.opacity = 0.15f + t * 0.85f;
        sliderOverlayDirty_ = true;
        EnsureUiAnimRunning();
    } else if (activeSliderDrag_ == 2) {
        float w = std::max(1.0f, rcRadiusSlider_.right - rcRadiusSlider_.left);
        float t = std::clamp((x - rcRadiusSlider_.left) / w, 0.0f, 1.0f);
        st.cornerRadius = std::round(t * 32.0f);
        sliderOverlayDirty_ = true;
        EnsureUiAnimRunning();
    }
}

void MainWindow::HandleHotkeyRecord(WPARAM vk) {
    if (recordingHotkeySlot_ == 0) return;
    if (vk == VK_ESCAPE) {
        recordingHotkeySlot_ = 0;
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) {
        return; // wait for main key
    }

    UINT mods = 0;
    if (::GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
    if (::GetKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
    if (::GetKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
    if ((::GetKeyState(VK_LWIN) & 0x8000) || (::GetKeyState(VK_RWIN) & 0x8000)) mods |= MOD_WIN;
    if (mods == 0) return; // Require at least one modifier for global hotkey safety

    HotkeySpec spec;
    spec.modifiers = mods;
    spec.vk = static_cast<UINT>(vk);
    spec.valid = true;
    std::string formatted = FormatHotkeyString(spec);
    if (formatted.empty()) return;

    switch (static_cast<HotkeyId>(recordingHotkeySlot_)) {
        case HotkeyId::PanicToggle:        config_.hotkeys.panicToggle = formatted; break;
        case HotkeyId::RegionSnip:         config_.hotkeys.regionSnip = formatted; break;
        case HotkeyId::WindowPicker:       config_.hotkeys.windowPicker = formatted; break;
        case HotkeyId::PeekHold:           config_.hotkeys.peekHold = formatted; break;
        case HotkeyId::DesktopIconsToggle: config_.hotkeys.desktopIconsToggle = formatted; break;
    }
    recordingHotkeySlot_ = 0;
    hotkeys_.ApplyConfig(config_.hotkeys);
    PersistConfig();
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::HandleClick(float x, float y) {
    if (tourActive_) {
        if (PtInRectF(rcTourSkip_, x, y)) {
            tourActive_ = false;
            config_.tourCompleted = true;
            PersistConfig();
        } else if (tourStep_ > 0 && PtInRectF(rcTourPrev_, x, y)) {
            --tourStep_;
            activeTab_ = (tourStep_ <= 1) ? StudioTab::LiveShields : static_cast<StudioTab>(tourStep_ - 1);
            EnsureUiAnimRunning();
        } else if (PtInRectF(rcTourNext_, x, y)) {
            if (tourStep_ >= 4) {
                tourActive_ = false;
                config_.tourCompleted = true;
                activeTab_ = StudioTab::LiveShields;
                EnsureUiAnimRunning();
                PersistConfig();
            } else {
                ++tourStep_;
                activeTab_ = (tourStep_ <= 1) ? StudioTab::LiveShields : static_cast<StudioTab>(tourStep_ - 1);
                EnsureUiAnimRunning();
            }
        }
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    customLabelBox_.focused = false;

    if (activeTab_ == StudioTab::Appearance) {
        if (PtInRectF(rcOpacitySlider_, x, y)) {
            activeSliderDrag_ = 1;
            ::SetCapture(hwnd_);
            HandleSliderDrag(x);
            return;
        }
        if (PtInRectF(rcRadiusSlider_, x, y)) {
            activeSliderDrag_ = 2;
            ::SetCapture(hwnd_);
            HandleSliderDrag(x);
            return;
        }
        if (customLabelBox_.HitTest(x, y)) {
            customLabelBox_.focused = true;
            customLabelBox_.caretPos = customLabelBox_.text.size();
            caretVisible_ = true;
            ::InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }

    // Check clickable UI items
    for (int i = static_cast<int>(clickItems_.size()) - 1; i >= 0; --i) {
        const auto item = clickItems_[static_cast<size_t>(i)];
        if (!PtInRectF(item.rect, x, y)) continue;

        switch (item.action) {
            case kActLangAuto: config_.language = "auto"; SyncLanguageAndScale(); return;
            case kActLangTr:   config_.language = "tr";   SyncLanguageAndScale(); return;
            case kActLangEn:   config_.language = "en";   SyncLanguageAndScale(); return;
            case kActScaleDown:
                config_.uiScalePercent = ClampUiScalePercent(config_.uiScalePercent - 10);
                SyncLanguageAndScale();
                return;
            case kActScaleReset:
                config_.uiScalePercent = 100;
                SyncLanguageAndScale();
                return;
            case kActScaleUp:
                config_.uiScalePercent = ClampUiScalePercent(config_.uiScalePercent + 10);
                SyncLanguageAndScale();
                return;
            case kActStartTour:
                StartSpotlightTour();
                return;
            case kActWinMin:
                ::ShowWindow(hwnd_, SW_MINIMIZE);
                return;
            case kActWinMax:
                ::ShowWindow(hwnd_, ::IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
                return;
            case kActWinClose:
                HideToTray();
                return;
            case kActSelectTab:
                SetActiveTab(static_cast<StudioTab>(item.index));
                return;

            // Live Shields
            case kActPickWindow:
                overlays_.StartWindowPicker([this](HWND) {
                    RefreshOpenWindows();
                });
                return;
            case kActDrawRegion:
                overlays_.StartRegionSnip([this](const PinnedRegion&) {
                    overlays_.SyncRegionsToProfile(config_.ActiveProfile());
                    PersistConfig();
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                });
                return;
            case kActTogglePanic:
                overlays_.TogglePanicVeil();
                return;
            case kActClearAll:
                overlays_.ClearAllOverlays();
                overlays_.SyncRegionsToProfile(config_.ActiveProfile());
                PersistConfig();
                return;
            case kActRefreshWindows:
                RefreshOpenWindows();
                return;
            case kActToggleWindowShield:
                if (item.hwndArg) {
                    if (overlays_.IsWindowShielded(item.hwndArg)) overlays_.RemoveWindowShield(item.hwndArg);
                    else overlays_.AddWindowShield(item.hwndArg, nullptr, false);
                }
                return;
            case kActToggleRegionClickThrough: {
                auto regs = overlays_.GetActiveRegions();
                for (const auto& r : regs) {
                    if (r.id == item.strArg) {
                        overlays_.SetRegionClickThrough(r.id, !r.clickThrough);
                        overlays_.SyncRegionsToProfile(config_.ActiveProfile());
                        PersistConfig();
                        break;
                    }
                }
                return;
            }
            case kActCycleRegionStyle:
                overlays_.CycleRegionStyle(item.strArg);
                overlays_.SyncRegionsToProfile(config_.ActiveProfile());
                PersistConfig();
                return;
            case kActDeleteRegion:
                overlays_.RemoveRegionVeil(item.strArg);
                overlays_.SyncRegionsToProfile(config_.ActiveProfile());
                PersistConfig();
                return;

            // Rules & Profiles
            case kActSelectProfile:
                ApplyProfileChange(item.strArg);
                return;
            case kActToggleAutoApply:
                config_.autoApplyRules = !config_.autoApplyRules;
                overlays_.SyncAutoRules(config_.ActiveProfile(), config_.autoApplyRules);
                PersistConfig();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            case kActAddRule: {
                AutoRule r;
                char idBuf[32];
                std::snprintf(idBuf, sizeof(idBuf), "rule_%u", static_cast<unsigned int>(::GetTickCount()));
                r.id = idBuf;
                r.enabled = true;
                if (ShowRuleEditorDialog(hwnd_, hInst_, engine_, CurrentLang(), config_.uiScalePercent, config_.excludeFromCapture, r)) {
                    config_.ActiveProfile().rules.push_back(std::move(r));
                    overlays_.SyncAutoRules(config_.ActiveProfile(), config_.autoApplyRules);
                    PersistConfig();
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
            case kActToggleRuleEnabled: {
                auto& rules = config_.ActiveProfile().rules;
                if (item.index >= 0 && static_cast<size_t>(item.index) < rules.size()) {
                    rules[static_cast<size_t>(item.index)].enabled = !rules[static_cast<size_t>(item.index)].enabled;
                    overlays_.SyncAutoRules(config_.ActiveProfile(), config_.autoApplyRules);
                    PersistConfig();
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
            case kActEditRule: {
                auto& rules = config_.ActiveProfile().rules;
                if (item.index >= 0 && static_cast<size_t>(item.index) < rules.size()) {
                    if (ShowRuleEditorDialog(hwnd_, hInst_, engine_, CurrentLang(), config_.uiScalePercent,
                                             config_.excludeFromCapture, rules[static_cast<size_t>(item.index)])) {
                        overlays_.SyncAutoRules(config_.ActiveProfile(), config_.autoApplyRules);
                        PersistConfig();
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
                return;
            }
            case kActDeleteRule: {
                auto& rules = config_.ActiveProfile().rules;
                if (item.index >= 0 && static_cast<size_t>(item.index) < rules.size()) {
                    if (ShowThemedConfirmDialog(hwnd_, hInst_, engine_, CurrentLang(), config_.uiScalePercent,
                                                config_.excludeFromCapture,
                                                Tr(CurrentLang(), StrId::ConfirmDeleteRuleTitle),
                                                Tr(CurrentLang(), StrId::ConfirmDeleteRuleBody), true)) {
                        rules.erase(rules.begin() + item.index);
                        overlays_.SyncAutoRules(config_.ActiveProfile(), config_.autoApplyRules);
                        PersistConfig();
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
                return;
            }

            // Appearance
            case kActSelectStyle: {
                auto& st = config_.ActiveProfile().style;
                st.style = static_cast<VeilStyle>(item.index);
                overlays_.SetDefaultStyle(st);
                PersistConfig();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
            case kActPickPrimaryColor: {
                auto& st = config_.ActiveProfile().style;
                if (ShowHsvColorPickerDialog(hwnd_, hInst_, engine_, CurrentLang(), config_.uiScalePercent,
                                             config_.excludeFromCapture, st.primaryColor)) {
                    overlays_.SetDefaultStyle(st);
                    PersistConfig();
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
            case kActPickAccentColor: {
                auto& st = config_.ActiveProfile().style;
                if (ShowHsvColorPickerDialog(hwnd_, hInst_, engine_, CurrentLang(), config_.uiScalePercent,
                                             config_.excludeFromCapture, st.accentColor)) {
                    overlays_.SetDefaultStyle(st);
                    PersistConfig();
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
            case kActToggleShowBadge: {
                auto& st = config_.ActiveProfile().style;
                st.showBadge = !st.showBadge;
                overlays_.SetDefaultStyle(st);
                PersistConfig();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }

            // Shortcuts & Presentation
            case kActRecordHotkey:
                recordingHotkeySlot_ = (recordingHotkeySlot_ == item.index) ? 0 : item.index;
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            case kActResetHotkeys:
                config_.hotkeys = HotkeyConfig{};
                recordingHotkeySlot_ = 0;
                hotkeys_.ApplyConfig(config_.hotkeys);
                PersistConfig();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            case kActToggleDesktopIcons:
                ToggleDesktopIconsPresentation();
                return;
            case kActToggleFloatingPill:
                ToggleFloatingPill();
                return;
            case kActToggleExcludeCapture:
                config_.excludeFromCapture = !config_.excludeFromCapture;
                SetWindowCaptureExclusion(hwnd_, config_.excludeFromCapture);
                pill_.SetCaptureExcluded(config_.excludeFromCapture);
                PersistConfig();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            case kActToggleStartMinimized:
                config_.startMinimized = !config_.startMinimized;
                PersistConfig();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            case kActDismissToast:
                statusNotice_.clear();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            default:
                return;
        }
    }

    // Drag window if user clicked empty top bar area
    if (y <= 54.0f * CurrentScale()) {
        ::ReleaseCapture();
        ::SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    }
}

// ============================================================================
// Window Procedure
// ============================================================================

LRESULT CALLBACK MainWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* self = reinterpret_cast<MainWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMsg(msg, wp, lp) : ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT MainWindow::HandleMsg(UINT msg, WPARAM wp, LPARAM lp) {
    if (msgTaskbarCreated_ != 0 && msg == msgTaskbarCreated_) {
        tray_.RecreateAfterExplorerRestart();
        return 0;
    }
    if (msgActivateExisting_ != 0 && msg == msgActivateExisting_) {
        ShowAndFocus();
        return 0;
    }

    switch (msg) {
        case WM_NCCALCSIZE: {
            if (wp == TRUE && ::IsZoomed(hwnd_)) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                HMONITOR mon = ::MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi = {};
                mi.cbSize = sizeof(mi);
                if (mon && ::GetMonitorInfoW(mon, &mi)) {
                    params->rgrc[0] = mi.rcWork;
                }
            }
            return 0;
        }

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            float s = CurrentScale();
            mmi->ptMinTrackSize.x = static_cast<LONG>(std::lround(780.0f * s));
            mmi->ptMinTrackSize.y = static_cast<LONG>(std::lround(540.0f * s));
            return 0;
        }

        case WM_NCHITTEST: {
            if (::IsZoomed(hwnd_)) return HTCLIENT;
            RECT wr = {};
            ::GetWindowRect(hwnd_, &wr);
            int x = static_cast<short>(LOWORD(lp));
            int y = static_cast<short>(HIWORD(lp));
            const int b = 6;
            bool left = x < wr.left + b;
            bool right = x >= wr.right - b;
            bool top = y < wr.top + b;
            bool bottom = y >= wr.bottom - b;
            if (top && left) return HTTOPLEFT;
            if (top && right) return HTTOPRIGHT;
            if (bottom && left) return HTBOTTOMLEFT;
            if (bottom && right) return HTBOTTOMRIGHT;
            if (left) return HTLEFT;
            if (right) return HTRIGHT;
            if (top) return HTTOP;
            if (bottom) return HTBOTTOM;
            return HTCLIENT;
        }

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            const RECT* suggested = reinterpret_cast<const RECT*>(lp);
            if (suggested) {
                ::SetWindowPos(hwnd_, nullptr,
                               suggested->left, suggested->top,
                               suggested->right - suggested->left,
                               suggested->bottom - suggested->top,
                               SWP_NOZORDER | SWP_NOACTIVATE);
            }
            canvas_.Release();
            ::InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_SIZE: {
            int w = LOWORD(lp);
            int h = HIWORD(lp);
            if (w > 0 && h > 0) {
                canvas_.Resize(w, h);
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            ::BeginPaint(hwnd_, &ps);
            Paint();
            ::EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_TIMER: {
            if (wp == kTimerCaret) {
                caretVisible_ = !caretVisible_;
                if (customLabelBox_.focused) ::InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (wp == kTimerPeekPoll) {
                bool held = IsHotkeyHeldAsync(hotkeys_.GetSpec(HotkeyId::PeekHold));
                overlays_.SetPeekActive(held);
            }
            return 0;
        }

        case WM_HOTKEY: {
            switch (static_cast<HotkeyId>(wp)) {
                case HotkeyId::PanicToggle:
                    overlays_.TogglePanicVeil();
                    break;
                case HotkeyId::RegionSnip:
                    overlays_.StartRegionSnip([this](const PinnedRegion&) {
                        overlays_.SyncRegionsToProfile(config_.ActiveProfile());
                        PersistConfig();
                    });
                    break;
                case HotkeyId::WindowPicker:
                    overlays_.StartWindowPicker([this](HWND) { RefreshOpenWindows(); });
                    break;
                case HotkeyId::PeekHold:
                    overlays_.SetPeekActive(true);
                    break;
                case HotkeyId::DesktopIconsToggle:
                    ToggleDesktopIconsPresentation();
                    break;
            }
            return 0;
        }

        case kWmTrayIcon:
            tray_.HandleTrayMessage(lp, CurrentLang(), config_, overlays_.IsPanicActive(), config_.desktopIconsHidden);
            return 0;

        case WM_MOUSEMOVE: {
            if (!mouseTracked_) {
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd_, 0};
                if (::TrackMouseEvent(&tme)) mouseTracked_ = true;
            }
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            if (activeSliderDrag_ != 0) {
                HandleSliderDrag(x);
                return 0;
            }
            UpdateHover(x, y);
            return 0;
        }

        case WM_MOUSELEAVE:
            mouseTracked_ = false;
            if (hoverItemIdx_ != -1 || hoverTourBtn_ != 0 || hoveredAnimKey_ != 0) {
                hoverItemIdx_ = -1;
                hoveredAnimKey_ = 0;
                hoverTourBtn_ = 0;
                for (auto& kv : hoverAnims_) {
                    kv.second.target = 0.0f;
                }
                EnsureUiAnimRunning();
            }
            return 0;

        case WM_CAPTURECHANGED:
            if (activeSliderDrag_ != 0) {
                activeSliderDrag_ = 0;
                if (sliderOverlayDirty_) {
                    overlays_.SetDefaultStyle(config_.ActiveProfile().style);
                    sliderOverlayDirty_ = false;
                }
                PersistConfig();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt = {};
                ::GetCursorPos(&pt);
                ::ScreenToClient(hwnd_, &pt);
                float fx = static_cast<float>(pt.x);
                float fy = static_cast<float>(pt.y);
                LPWSTR cur = IDC_ARROW;
                if (!tourActive_ && activeTab_ == StudioTab::Appearance && customLabelBox_.HitTest(fx, fy)) {
                    cur = IDC_IBEAM;
                } else if (hoverItemIdx_ >= 0 || hoverTourBtn_ != 0 ||
                           (!tourActive_ && activeTab_ == StudioTab::Appearance &&
                            (PtInRectF(rcOpacitySlider_, fx, fy) || PtInRectF(rcRadiusSlider_, fx, fy)))) {
                    cur = IDC_HAND;
                }
                ::SetCursor(::LoadCursorW(nullptr, cur));
                return TRUE;
            }
            break;

        case WM_LBUTTONDOWN: {
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            HandleClick(x, y);
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            if (!tourActive_) {
                float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
                float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
                if (y <= 54.0f * CurrentScale()) {
                    bool hitBtn = false;
                    for (const auto& it : clickItems_) {
                        if (PtInRectF(it.rect, x, y)) { hitBtn = true; break; }
                    }
                    if (!hitBtn) {
                        ::ShowWindow(hwnd_, ::IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
                        return 0;
                    }
                }
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (activeSliderDrag_ != 0) {
                activeSliderDrag_ = 0;
                ::ReleaseCapture();
                if (sliderOverlayDirty_) {
                    overlays_.SetDefaultStyle(config_.ActiveProfile().style);
                    sliderOverlayDirty_ = false;
                }
                PersistConfig();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            POINT pt = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
            ::ScreenToClient(hwnd_, &pt);
            float fx = static_cast<float>(pt.x);
            float fy = static_cast<float>(pt.y);

            if (activeTab_ == StudioTab::LiveShields) {
                if (PtInRectF(rcRegListArea_, fx, fy) && maxRegionsScrollY_ > 0.0f) {
                    targetRegionsScrollY_ = std::clamp(targetRegionsScrollY_ - static_cast<float>(delta) * 0.45f, 0.0f, maxRegionsScrollY_);
                    EnsureUiAnimRunning();
                } else if (maxScrollY_ > 0.0f) {
                    targetScrollY_ = std::clamp(targetScrollY_ - static_cast<float>(delta) * 0.45f, 0.0f, maxScrollY_);
                    EnsureUiAnimRunning();
                }
            } else if (activeTab_ == StudioTab::RulesProfiles && maxRulesScrollY_ > 0.0f) {
                targetRulesScrollY_ = std::clamp(targetRulesScrollY_ - static_cast<float>(delta) * 0.45f, 0.0f, maxRulesScrollY_);
                EnsureUiAnimRunning();
            }
            return 0;
        }

        case WM_CHAR: {
            if (customLabelBox_.focused && activeTab_ == StudioTab::Appearance) {
                if (customLabelBox_.HandleChar(static_cast<wchar_t>(wp))) {
                    config_.ActiveProfile().style.customLabel = WideToUtf8(customLabelBox_.text);
                    overlays_.SetDefaultStyle(config_.ActiveProfile().style);
                    PersistConfig();
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_KEYDOWN: {
            if (recordingHotkeySlot_ != 0) {
                HandleHotkeyRecord(wp);
                return 0;
            }
            if (tourActive_ && wp == VK_ESCAPE) {
                tourActive_ = false;
                config_.tourCompleted = true;
                PersistConfig();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (customLabelBox_.focused && activeTab_ == StudioTab::Appearance) {
                if (customLabelBox_.HandleKeyDown(wp, hwnd_)) {
                    config_.ActiveProfile().style.customLabel = WideToUtf8(customLabelBox_.text);
                    overlays_.SetDefaultStyle(config_.ActiveProfile().style);
                    PersistConfig();
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
            }
            if (wp == VK_F5 && activeTab_ == StudioTab::LiveShields) {
                RefreshOpenWindows();
                return 0;
            }
            // Ctrl + +/-/0 UI Scale & Ctrl+1..4 Tab shortcuts
            if (::GetKeyState(VK_CONTROL) & 0x8000) {
                if (wp >= '1' && wp <= '4' && !tourActive_) {
                    SetActiveTab(static_cast<StudioTab>(wp - '1'));
                    return 0;
                }
                if (wp == VK_OEM_PLUS || wp == VK_ADD) {
                    config_.uiScalePercent = ClampUiScalePercent(config_.uiScalePercent + 10);
                    SyncLanguageAndScale();
                    return 0;
                }
                if (wp == VK_OEM_MINUS || wp == VK_SUBTRACT) {
                    config_.uiScalePercent = ClampUiScalePercent(config_.uiScalePercent - 10);
                    SyncLanguageAndScale();
                    return 0;
                }
                if (wp == '0' || wp == VK_NUMPAD0) {
                    config_.uiScalePercent = 100;
                    SyncLanguageAndScale();
                    return 0;
                }
            }
            break;
        }

        case WM_CLOSE:
            if (!quitting_) {
                HideToTray();
                return 0;
            }
            break;

        case WM_QUERYENDSESSION:
        case WM_ENDSESSION:
            if (config_.desktopIconsHidden) {
                SetDesktopIconsHidden(false, config_);
            }
            return TRUE;

        case WM_DESTROY:
            ::KillTimer(hwnd_, kTimerCaret);
            ::KillTimer(hwnd_, kTimerPeekPoll);
            uiAnimRunning_ = false;
            sliderOverlayDirty_ = false;
            if (config_.desktopIconsHidden) {
                SetDesktopIconsHidden(false, config_);
            }
            hotkeys_.UnregisterAll();
            tracker_.StopHooks();
            tray_.Remove();
            pill_.Destroy();
            overlays_.Shutdown();
            canvas_.Release();
            hwnd_ = nullptr;
            ::PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return ::DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace veil
