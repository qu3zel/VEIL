#include "ui/shield_overlay.h"

#include <cmath>
#include <cstdio>

namespace veil {

namespace {

constexpr const wchar_t* kClsShield = L"VEIL_WindowShield";
constexpr const wchar_t* kClsRegion = L"VEIL_RegionVeil";
constexpr const wchar_t* kClsPanic  = L"VEIL_PanicVeil";
constexpr const wchar_t* kClsSnip   = L"VEIL_RegionSnip";
constexpr const wchar_t* kClsPicker = L"VEIL_WindowPicker";
constexpr const wchar_t* kClsAnimHost = L"VEIL_OverlayAnimHost";

constexpr UINT_PTR kPanicAnimTimerId   = 901;
constexpr UINT_PTR kOverlayAnimTimerId = 902;
constexpr float kPanicAnimDurationSec = 0.18f;

constexpr UINT kCtxToggleClickThrough = 3001;
constexpr UINT kCtxCycleStyle         = 3002;
constexpr UINT kCtxRemoveRegion       = 3003;

float EaseOutCubic(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

int DetectResizeEdge(int localX, int localY, int w, int h, int margin) noexcept {
    int edge = 0;
    if (localX <= margin) edge |= 1;
    else if (localX >= w - margin) edge |= 2;
    if (localY <= margin) edge |= 4;
    else if (localY >= h - margin) edge |= 8;
    return edge;
}

LPWSTR CursorForEdge(int edge) noexcept {
    if (edge == (1 | 4) || edge == (2 | 8)) return IDC_SIZENWSE;
    if (edge == (2 | 4) || edge == (1 | 8)) return IDC_SIZENESW;
    if (edge == 1 || edge == 2) return IDC_SIZEWE;
    if (edge == 4 || edge == 8) return IDC_SIZENS;
    return IDC_SIZEALL;
}

HWND FindTargetWindowAtPoint(POINT pt) {
    struct Ctx {
        POINT pt;
        DWORD selfPid;
        HWND result;
    } ctx{pt, ::GetCurrentProcessId(), nullptr};

    ::EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lParam);
        if (!WindowTracker::IsWindowEligible(hwnd) || ::IsIconic(hwnd)) return TRUE;
        DWORD pid = 0;
        ::GetWindowThreadProcessId(hwnd, &pid);
        if (pid == c->selfPid) return TRUE;

        RECT rc = WindowTracker::GetWindowVisibleBounds(hwnd);
        if (::PtInRect(&rc, c->pt)) {
            c->result = hwnd;
            return FALSE; // EnumWindows traverses in Z-order from top to bottom!
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    return ctx.result;
}

} // namespace

OverlayManager::OverlayManager(D2DEngine& engine) : engine_(engine) {
    ::QueryPerformanceFrequency(&perfFreq_);
    ::QueryPerformanceCounter(&lastOverlayTick_);
}

OverlayManager::~OverlayManager() {
    Shutdown();
}

void OverlayManager::Initialize(HINSTANCE hInst, Lang lang, const StyleSettings& defaultStyle) {
    hInst_ = hInst;
    lang_ = lang;
    defaultStyle_ = defaultStyle;
    RegisterOverlayClasses();
    if (!animHostHwnd_ && hInst_) {
        animHostHwnd_ = ::CreateWindowExW(
            0, kClsAnimHost, L"", 0, 0, 0, 0, 0,
            HWND_MESSAGE, nullptr, hInst_, this);
    }
}

void OverlayManager::RegisterOverlayClasses() {
    if (classesRegistered_ || !hInst_) return;
    auto reg = [&](const wchar_t* name, WNDPROC proc, LPWSTR cursor) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = proc;
        wc.hInstance = hInst_;
        wc.hCursor = ::LoadCursorW(nullptr, cursor);
        wc.lpszClassName = name;
        ::RegisterClassExW(&wc);
    };
    reg(kClsShield,   ShieldWndProc,   IDC_ARROW);
    reg(kClsRegion,   RegionWndProc,   IDC_SIZEALL);
    reg(kClsPanic,    PanicWndProc,    IDC_ARROW);
    reg(kClsSnip,     SnipWndProc,     IDC_CROSS);
    reg(kClsPicker,   PickerWndProc,   IDC_CROSS);
    reg(kClsAnimHost, AnimHostWndProc, IDC_ARROW);
    classesRegistered_ = true;
}

void OverlayManager::Shutdown() {
    if (animHostHwnd_) {
        ::KillTimer(animHostHwnd_, kOverlayAnimTimerId);
        overlayAnimRunning_ = false;
        if (::IsWindow(animHostHwnd_)) ::DestroyWindow(animHostHwnd_);
        animHostHwnd_ = nullptr;
    }
    CancelRegionSnip();
    CancelWindowPicker();
    SetPanicVeil(false);
    for (auto& pw : panicWindows_) {
        if (pw && pw->hwnd && ::IsWindow(pw->hwnd)) {
            ::KillTimer(pw->hwnd, kPanicAnimTimerId);
            ::DestroyWindow(pw->hwnd);
        }
    }
    panicWindows_.clear();
    ClearAllWindowShields();
    ClearAllRegionVeils();
}

void OverlayManager::SetLanguage(Lang lang) {
    lang_ = lang;
    for (auto& kv : shields_) {
        kv.second->dirtyRender = true;
        RenderShield(*kv.second);
    }
    for (auto& rw : regions_) RenderRegion(*rw);
    if (!panicWindows_.empty()) RenderPanicAll();
}

void OverlayManager::SetDefaultStyle(const StyleSettings& style) {
    defaultStyle_ = style;
    for (auto& kv : shields_) {
        if (!kv.second->useCustomStyle) {
            kv.second->style = style;
            kv.second->dirtyRender = true;
        }
        RenderShield(*kv.second);
    }
    for (auto& rw : regions_) {
        if (rw->data.useDefaultStyle) {
            rw->data.style = style.style;
            rw->data.customColor = style.primaryColor;
            rw->data.opacity = style.opacity;
            rw->data.cornerRadius = style.cornerRadius;
        }
        RenderRegion(*rw);
    }
    if (!panicWindows_.empty()) RenderPanicAll();
}

void OverlayManager::NotifyChanged() {
    if (onStateChanged_) onStateChanged_();
}

BYTE OverlayManager::ComputeOverlayAlpha(float fadeAlpha) const noexcept {
    float eff = std::clamp(fadeAlpha * peekMul_, 0.04f, 1.0f);
    return static_cast<BYTE>(std::clamp(static_cast<int>(std::lround(eff * 255.0f)), 10, 255));
}

void OverlayManager::EnsureOverlayAnimRunning() {
    if (!animHostHwnd_ || !::IsWindow(animHostHwnd_) || overlayAnimRunning_) return;
    ::QueryPerformanceCounter(&lastOverlayTick_);
    ::SetTimer(animHostHwnd_, kOverlayAnimTimerId, 16, nullptr);
    overlayAnimRunning_ = true;
}

void OverlayManager::StepOverlayAnimations() {
    LARGE_INTEGER now = {};
    ::QueryPerformanceCounter(&now);
    float dt = (perfFreq_.QuadPart > 0)
        ? static_cast<float>(now.QuadPart - lastOverlayTick_.QuadPart) / static_cast<float>(perfFreq_.QuadPart)
        : 0.016f;
    lastOverlayTick_ = now;
    dt = std::clamp(dt, 0.002f, 0.05f);

    bool any = false;
    bool peekMoved = SmoothToward(peekMul_, targetPeekMul_, dt, 22.0f, 0.004f);
    if (peekMoved) any = true;

    for (auto& kv : shields_) {
        auto& sw = *kv.second;
        bool moved = SmoothToward(sw.fadeAlpha, 1.0f, dt, 20.0f, 0.005f);
        if (moved || peekMoved) {
            any = true;
            if (sw.overlayHwnd && ::IsWindow(sw.overlayHwnd) && ::IsWindowVisible(sw.overlayHwnd)) {
                sw.surface.PresentOnly(sw.overlayHwnd, sw.lastBounds.left, sw.lastBounds.top,
                                       ComputeOverlayAlpha(sw.fadeAlpha));
            }
        }
    }

    for (auto& rw : regions_) {
        bool moved = SmoothToward(rw->fadeAlpha, 1.0f, dt, 20.0f, 0.005f);
        if (moved || peekMoved) {
            any = true;
            if (rw->hwnd && ::IsWindow(rw->hwnd)) {
                rw->surface.PresentOnly(rw->hwnd, rw->data.bounds.left, rw->data.bounds.top,
                                        ComputeOverlayAlpha(rw->fadeAlpha));
            }
        }
    }

    if (pickerHwnd_ && pickerHoverTarget_) {
        float tl = static_cast<float>(pickerHoverRect_.left);
        float tt = static_cast<float>(pickerHoverRect_.top);
        float tr = static_cast<float>(pickerHoverRect_.right);
        float tb = static_cast<float>(pickerHoverRect_.bottom);
        bool pm = false;
        if (SmoothToward(pickerAnimL_, tl, dt, 24.0f, 0.5f)) pm = true;
        if (SmoothToward(pickerAnimT_, tt, dt, 24.0f, 0.5f)) pm = true;
        if (SmoothToward(pickerAnimR_, tr, dt, 24.0f, 0.5f)) pm = true;
        if (SmoothToward(pickerAnimB_, tb, dt, 24.0f, 0.5f)) pm = true;
        if (pm) {
            any = true;
            RenderPickerOverlay();
        }
    }

    if (!any) {
        if (animHostHwnd_) ::KillTimer(animHostHwnd_, kOverlayAnimTimerId);
        overlayAnimRunning_ = false;
    }
}

LRESULT CALLBACK OverlayManager::AnimHostWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* mgr = reinterpret_cast<OverlayManager*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (mgr && msg == WM_TIMER && wp == kOverlayAnimTimerId) {
        mgr->StepOverlayAnimations();
        return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// Window Shields (WDA_NONE — visible in OBS/Discord/Zoom)
// ============================================================================

bool OverlayManager::AddWindowShield(HWND targetHwnd, const StyleSettings* overrideStyle, bool autoApplied) {
    if (!targetHwnd || !::IsWindow(targetHwnd)) return false;
    RegisterOverlayClasses();

    if (auto it = shields_.find(targetHwnd); it != shields_.end()) {
        if (overrideStyle) {
            it->second->style = *overrideStyle;
            it->second->useCustomStyle = true;
            it->second->dirtyRender = true;
        }
        SyncShieldPlacement(*it->second);
        RenderShield(*it->second);
        return true;
    }

    WindowInfo info;
    WindowTracker::QueryWindowInfo(targetHwnd, info);

    auto sw = std::make_unique<ShieldWindow>();
    sw->targetHwnd = targetHwnd;
    sw->style = overrideStyle ? *overrideStyle : defaultStyle_;
    sw->useCustomStyle = (overrideStyle != nullptr);
    sw->autoApplied = autoApplied;
    sw->title = info.titleW;
    sw->processName = info.processNameW;

    DWORD exStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
    sw->overlayHwnd = ::CreateWindowExW(
        exStyle, kClsShield, L"VEIL Shield",
        WS_POPUP, 0, 0, 100, 100,
        nullptr, nullptr, hInst_, sw.get());
    if (!sw->overlayHwnd) return false;

    // Broadcast-visible privacy shield (must be captured by OBS/Discord/Zoom!)
    SetWindowCaptureExclusion(sw->overlayHwnd, false);

    ShieldWindow* raw = sw.get();
    shields_.emplace(targetHwnd, std::move(sw));

    SyncShieldPlacement(*raw);
    RenderShield(*raw);
    EnsureOverlayAnimRunning();
    NotifyChanged();
    return true;
}

bool OverlayManager::RemoveWindowShield(HWND targetHwnd) {
    auto it = shields_.find(targetHwnd);
    if (it == shields_.end()) return false;
    if (it->second->overlayHwnd && ::IsWindow(it->second->overlayHwnd)) {
        ::DestroyWindow(it->second->overlayHwnd);
    }
    shields_.erase(it);
    NotifyChanged();
    return true;
}

bool OverlayManager::IsWindowShielded(HWND targetHwnd) const {
    return shields_.find(targetHwnd) != shields_.end();
}

void OverlayManager::ClearAllWindowShields() {
    if (shields_.empty()) return;
    for (auto& kv : shields_) {
        if (kv.second->overlayHwnd && ::IsWindow(kv.second->overlayHwnd)) {
            ::DestroyWindow(kv.second->overlayHwnd);
        }
    }
    shields_.clear();
    NotifyChanged();
}

void OverlayManager::ClearAutoRuleShields() {
    bool removedAny = false;
    for (auto it = shields_.begin(); it != shields_.end();) {
        if (it->second->autoApplied) {
            if (it->second->overlayHwnd && ::IsWindow(it->second->overlayHwnd)) {
                ::DestroyWindow(it->second->overlayHwnd);
            }
            it = shields_.erase(it);
            removedAny = true;
        } else {
            ++it;
        }
    }
    if (removedAny) NotifyChanged();
}

void OverlayManager::SyncAutoRules(const VeilProfile& profile, bool autoApplyEnabled) {
    if (!autoApplyEnabled) {
        ClearAutoRuleShields();
        return;
    }

    auto windows = WindowTracker::EnumerateTopLevelWindows();
    std::unordered_map<HWND, StyleSettings> desired;
    for (const auto& w : windows) {
        if (const AutoRule* rule = WindowTracker::MatchWindowRule(w, profile.rules)) {
            desired[w.hwnd] = WindowTracker::ResolveEffectiveStyle(profile.style, rule);
        }
    }

    // Remove auto-applied shields that no longer match
    for (auto it = shields_.begin(); it != shields_.end();) {
        if (it->second->autoApplied && desired.find(it->first) == desired.end()) {
            if (it->second->overlayHwnd && ::IsWindow(it->second->overlayHwnd)) {
                ::DestroyWindow(it->second->overlayHwnd);
            }
            it = shields_.erase(it);
        } else {
            ++it;
        }
    }

    // Add missing auto-applied shields
    for (const auto& kv : desired) {
        if (shields_.find(kv.first) == shields_.end()) {
            AddWindowShield(kv.first, &kv.second, true);
        }
    }
}

void OverlayManager::OnWindowEvent(const WindowEvent& ev, const VeilProfile& profile, bool autoApplyEnabled) {
    if (!ev.hwnd) return;

    if (ev.kind == WindowEventKind::Destroyed) {
        if (IsWindowShielded(ev.hwnd)) {
            RemoveWindowShield(ev.hwnd);
        }
        return;
    }

    if (auto it = shields_.find(ev.hwnd); it != shields_.end()) {
        if (ev.kind == WindowEventKind::TitleChanged) {
            WindowInfo info;
            if (WindowTracker::QueryWindowInfo(ev.hwnd, info)) {
                it->second->title = info.titleW;
                // Re-check auto rule if title changed
                if (it->second->autoApplied && autoApplyEnabled) {
                    if (!WindowTracker::MatchWindowRule(info, profile.rules)) {
                        RemoveWindowShield(ev.hwnd);
                        return;
                    }
                }
            }
        }
        SyncShieldPlacement(*it->second);
        RenderShield(*it->second);
        return;
    }

    // Keep all shields Z-ordered cleanly when focus changes across unrelated windows
    if (ev.kind == WindowEventKind::ForegroundChanged && !shields_.empty()) {
        for (auto& kv : shields_) {
            SyncShieldPlacement(*kv.second);
            if (kv.second->dirtyRender) {
                RenderShield(*kv.second);
            }
        }
    }

    // When a window is shown, uncloaked, foregrounded, or changes title, evaluate auto-rules with zero polling
    if (autoApplyEnabled &&
        (ev.kind == WindowEventKind::Shown ||
         ev.kind == WindowEventKind::Uncloaked ||
         ev.kind == WindowEventKind::ForegroundChanged ||
         ev.kind == WindowEventKind::TitleChanged ||
         ev.kind == WindowEventKind::Restored)) {
        if (WindowTracker::IsWindowEligible(ev.hwnd)) {
            WindowInfo info;
            if (WindowTracker::QueryWindowInfo(ev.hwnd, info)) {
                if (const AutoRule* rule = WindowTracker::MatchWindowRule(info, profile.rules)) {
                    StyleSettings eff = WindowTracker::ResolveEffectiveStyle(profile.style, rule);
                    AddWindowShield(ev.hwnd, &eff, true);
                }
            }
        }
    }
}

void OverlayManager::SyncShieldPlacement(ShieldWindow& sw) {
    if (!sw.overlayHwnd || !::IsWindow(sw.overlayHwnd)) return;
    if (!::IsWindow(sw.targetHwnd)) {
        ::ShowWindow(sw.overlayHwnd, SW_HIDE);
        return;
    }

    bool shouldHide = !::IsWindowVisible(sw.targetHwnd) ||
                      ::IsIconic(sw.targetHwnd) ||
                      WindowTracker::IsWindowCloaked(sw.targetHwnd);
    if (shouldHide) {
        ::ShowWindow(sw.overlayHwnd, SW_HIDE);
        return;
    }

    RECT rc = WindowTracker::GetWindowVisibleBounds(sw.targetHwnd);
    int w = static_cast<int>(rc.right - rc.left);
    int h = static_cast<int>(rc.bottom - rc.top);
    if (w < 8 || h < 8) {
        ::ShowWindow(sw.overlayHwnd, SW_HIDE);
        return;
    }

    sw.lastBounds = rc;

    // Place shield directly above target window in Z-order (respecting windows in front of target)
    LONG_PTR targetEx = ::GetWindowLongPtrW(sw.targetHwnd, GWL_EXSTYLE);
    bool targetTopmost = (targetEx & WS_EX_TOPMOST) != 0;

    HWND insertAfter = targetTopmost ? HWND_TOPMOST : HWND_TOP;
    HWND prev = ::GetWindow(sw.targetHwnd, GW_HWNDPREV);
    if (prev == sw.overlayHwnd) {
        prev = ::GetWindow(sw.overlayHwnd, GW_HWNDPREV);
    }
    if (prev != nullptr && prev != sw.overlayHwnd) {
        insertAfter = prev;
    }

    bool wasVisible = ::IsWindowVisible(sw.overlayHwnd) != FALSE;
    ::SetWindowPos(
        sw.overlayHwnd,
        insertAfter,
        rc.left, rc.top, w, h,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (!wasVisible) {
        sw.dirtyRender = true;
    }
}

void OverlayManager::RenderShield(ShieldWindow& sw) {
    if (!sw.overlayHwnd || !::IsWindow(sw.overlayHwnd) || !::IsWindowVisible(sw.overlayHwnd)) return;
    int w = static_cast<int>(sw.lastBounds.right - sw.lastBounds.left);
    int h = static_cast<int>(sw.lastBounds.bottom - sw.lastBounds.top);
    if (w < 8 || h < 8) return;
    UINT dpi = GetDpiForWindowSafe(sw.overlayHwnd);
    if (!sw.dirtyRender && sw.renderedW == w && sw.renderedH == h && sw.renderedDpi == dpi) {
        return;
    }
    if (!sw.surface.EnsureSize(engine_, w, h)) return;

    float scale = static_cast<float>(dpi) / 96.0f;

    std::wstring badge = !sw.style.customLabel.empty()
        ? Utf8ToWide(sw.style.customLabel)
        : std::wstring(Tr(lang_, StrId::OverlayDefaultBadge));

    if (auto* rt = sw.surface.BeginDraw()) {
        DrawVeilSurface(rt, engine_, D2D1::RectF(0, 0, static_cast<float>(w), static_cast<float>(h)),
                        sw.style, badge, scale, 1.0f, false, L"", false);
        if (sw.surface.EndDrawAndPresent(sw.overlayHwnd, sw.lastBounds.left, sw.lastBounds.top,
                                         ComputeOverlayAlpha(sw.fadeAlpha))) {
            sw.dirtyRender = false;
            sw.renderedW = w;
            sw.renderedH = h;
            sw.renderedDpi = dpi;
        }
    }
}

std::vector<ShieldSummary> OverlayManager::GetActiveShields() const {
    std::vector<ShieldSummary> out;
    out.reserve(shields_.size());
    for (const auto& kv : shields_) {
        ShieldSummary s;
        s.targetHwnd = kv.first;
        s.title = kv.second->title;
        s.processName = kv.second->processName;
        s.autoApplied = kv.second->autoApplied;
        out.push_back(std::move(s));
    }
    return out;
}

HWND OverlayManager::GetWindowShieldHwnd(HWND targetHwnd) const {
    auto it = shields_.find(targetHwnd);
    return (it != shields_.end()) ? it->second->overlayHwnd : nullptr;
}

LRESULT CALLBACK OverlayManager::ShieldWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// Region Veils (WDA_NONE — draggable, resizable, Click-Through + Hold-to-Peek)
// ============================================================================

std::string OverlayManager::AddRegionVeil(const PinnedRegion& region) {
    RegisterOverlayClasses();

    auto rw = std::make_unique<RegionWindow>();
    rw->data = region;
    auto idExists = [&](const std::string& candidate) {
        for (const auto& existing : regions_) {
            if (existing->data.id == candidate) return true;
        }
        return false;
    };
    int assignedSeq = nextRegionSeq_;
    if (rw->data.id.empty() || idExists(rw->data.id)) {
        do {
            assignedSeq = nextRegionSeq_++;
            rw->data.id = "region_" + std::to_string(assignedSeq);
        } while (idExists(rw->data.id));
    }
    if (rw->data.name.empty()) {
        std::wstring prefix = Tr(lang_, StrId::RegionDefaultPrefix);
        rw->data.name = WideToUtf8(prefix) + " #" + std::to_string(assignedSeq);
    }
    rw->data.bounds = ClampRectToVirtualScreen(rw->data.bounds, 90, 60);

    DWORD exStyle = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    if (rw->data.clickThrough) exStyle |= WS_EX_TRANSPARENT;

    int w = static_cast<int>(rw->data.bounds.right - rw->data.bounds.left);
    int h = static_cast<int>(rw->data.bounds.bottom - rw->data.bounds.top);

    rw->hwnd = ::CreateWindowExW(
        exStyle, kClsRegion, L"VEIL Region",
        WS_POPUP,
        rw->data.bounds.left, rw->data.bounds.top, w, h,
        nullptr, nullptr, hInst_, this);
    if (!rw->hwnd) return {};

    ::SetWindowLongPtrW(rw->hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    // Visible on OBS/Discord/Zoom stream!
    SetWindowCaptureExclusion(rw->hwnd, false);
    ::ShowWindow(rw->hwnd, SW_SHOWNOACTIVATE);

    std::string id = rw->data.id;
    RegionWindow* raw = rw.get();
    regions_.push_back(std::move(rw));
    RenderRegion(*raw);
    EnsureOverlayAnimRunning();
    NotifyChanged();
    return id;
}

bool OverlayManager::RemoveRegionVeil(const std::string& id) {
    for (auto it = regions_.begin(); it != regions_.end(); ++it) {
        if ((*it)->data.id == id) {
            if ((*it)->hwnd && ::IsWindow((*it)->hwnd)) {
                ::DestroyWindow((*it)->hwnd);
            }
            regions_.erase(it);
            NotifyChanged();
            return true;
        }
    }
    return false;
}

bool OverlayManager::SetRegionClickThrough(const std::string& id, bool clickThrough) {
    for (auto& rw : regions_) {
        if (rw->data.id == id) {
            rw->data.clickThrough = clickThrough;
            if (rw->hwnd && ::IsWindow(rw->hwnd)) {
                LONG_PTR ex = ::GetWindowLongPtrW(rw->hwnd, GWL_EXSTYLE);
                if (clickThrough) ex |= WS_EX_TRANSPARENT;
                else ex &= ~WS_EX_TRANSPARENT;
                ::SetWindowLongPtrW(rw->hwnd, GWL_EXSTYLE, ex);
                ::SetWindowPos(rw->hwnd, nullptr, 0, 0, 0, 0,
                               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }
            RenderRegion(*rw);
            NotifyChanged();
            return true;
        }
    }
    return false;
}

bool OverlayManager::CycleRegionStyle(const std::string& id) {
    for (auto& rw : regions_) {
        if (rw->data.id == id) {
            rw->data.useDefaultStyle = false;
            int next = (static_cast<int>(rw->data.style) + 1) % 4;
            rw->data.style = static_cast<VeilStyle>(next);
            RenderRegion(*rw);
            NotifyChanged();
            return true;
        }
    }
    return false;
}

void OverlayManager::ClearAllRegionVeils() {
    if (regions_.empty()) return;
    for (auto& rw : regions_) {
        if (rw->hwnd && ::IsWindow(rw->hwnd)) {
            ::DestroyWindow(rw->hwnd);
        }
    }
    regions_.clear();
    NotifyChanged();
}

void OverlayManager::LoadProfileRegions(const VeilProfile& profile) {
    ClearAllRegionVeils();
    for (const auto& reg : profile.regions) {
        if (reg.enabled) {
            AddRegionVeil(reg);
        }
    }
}

void OverlayManager::SyncRegionsToProfile(VeilProfile& profile) const {
    profile.regions.clear();
    for (const auto& rw : regions_) {
        profile.regions.push_back(rw->data);
    }
}

std::vector<RegionSummary> OverlayManager::GetActiveRegions() const {
    std::vector<RegionSummary> out;
    out.reserve(regions_.size());
    for (const auto& rw : regions_) {
        RegionSummary s;
        s.id = rw->data.id;
        s.name = rw->data.name;
        s.bounds = rw->data.bounds;
        s.clickThrough = rw->data.clickThrough;
        s.style = rw->data.useDefaultStyle ? defaultStyle_.style : rw->data.style;
        out.push_back(std::move(s));
    }
    return out;
}

HWND OverlayManager::GetRegionVeilHwnd(const std::string& id) const {
    for (const auto& rw : regions_) {
        if (rw->data.id == id) return rw->hwnd;
    }
    return nullptr;
}

void OverlayManager::RenderRegion(RegionWindow& rw) {
    if (!rw.hwnd || !::IsWindow(rw.hwnd)) return;
    int w = static_cast<int>(rw.data.bounds.right - rw.data.bounds.left);
    int h = static_cast<int>(rw.data.bounds.bottom - rw.data.bounds.top);
    if (w < 20 || h < 20) return;
    if (!rw.surface.EnsureSize(engine_, w, h)) return;

    UINT dpi = GetDpiForWindowSafe(rw.hwnd);
    float scale = static_cast<float>(dpi) / 96.0f;

    StyleSettings st = defaultStyle_;
    if (!rw.data.useDefaultStyle) {
        st.style = rw.data.style;
        st.primaryColor = rw.data.customColor;
        st.opacity = rw.data.opacity;
        st.cornerRadius = rw.data.cornerRadius;
    }

    std::wstring badge = !st.customLabel.empty()
        ? Utf8ToWide(st.customLabel)
        : Utf8ToWide(rw.data.name);
    if (badge.empty()) badge = Tr(lang_, StrId::OverlayDefaultBadge);

    if (auto* rt = rw.surface.BeginDraw()) {
        DrawVeilSurface(
            rt, engine_,
            D2D1::RectF(0, 0, static_cast<float>(w), static_cast<float>(h)),
            st, badge, scale, 1.0f,
            rw.data.clickThrough,
            Tr(lang_, StrId::OverlayClickThroughBadge),
            rw.hovered && !rw.data.clickThrough);
        rw.surface.EndDrawAndPresent(rw.hwnd, rw.data.bounds.left, rw.data.bounds.top,
                                     ComputeOverlayAlpha(rw.fadeAlpha));
    }
}

LRESULT CALLBACK OverlayManager::RegionWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* mgr = reinterpret_cast<OverlayManager*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (mgr) {
        for (auto& rw : mgr->regions_) {
            if (rw->hwnd == hwnd) {
                return mgr->HandleRegionMsg(*rw, msg, wp, lp);
            }
        }
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT OverlayManager::HandleRegionMsg(RegionWindow& rw, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_MOUSEMOVE: {
            int x = static_cast<short>(LOWORD(lp));
            int y = static_cast<short>(HIWORD(lp));
            int w = static_cast<int>(rw.data.bounds.right - rw.data.bounds.left);
            int h = static_cast<int>(rw.data.bounds.bottom - rw.data.bounds.top);

            if (!rw.hovered) {
                rw.hovered = true;
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, rw.hwnd, 0};
                ::TrackMouseEvent(&tme);
                RenderRegion(rw);
            }

            if (rw.dragging) {
                POINT pt = {};
                ::GetCursorPos(&pt);
                int dx = pt.x - rw.dragStartScreen.x;
                int dy = pt.y - rw.dragStartScreen.y;
                RECT nr = rw.dragStartRect;
                if (rw.resizeEdge == 0) {
                    ::OffsetRect(&nr, dx, dy);
                } else {
                    if (rw.resizeEdge & 1) nr.left = std::min(nr.right - 90, nr.left + dx);
                    if (rw.resizeEdge & 2) nr.right = std::max(nr.left + 90, nr.right + dx);
                    if (rw.resizeEdge & 4) nr.top = std::min(nr.bottom - 60, nr.top + dy);
                    if (rw.resizeEdge & 8) nr.bottom = std::max(nr.top + 60, nr.bottom + dy);
                }
                rw.data.bounds = ClampRectToVirtualScreen(nr, 90, 60);
                RenderRegion(rw);
                return 0;
            }

            int edge = DetectResizeEdge(x, y, w, h, 10);
            ::SetCursor(::LoadCursorW(nullptr, CursorForEdge(edge)));
            return 0;
        }

        case WM_MOUSELEAVE:
            rw.hovered = false;
            RenderRegion(rw);
            return 0;

        case WM_LBUTTONDOWN: {
            int x = static_cast<short>(LOWORD(lp));
            int y = static_cast<short>(HIWORD(lp));
            int w = static_cast<int>(rw.data.bounds.right - rw.data.bounds.left);
            int h = static_cast<int>(rw.data.bounds.bottom - rw.data.bounds.top);
            rw.dragging = true;
            rw.resizeEdge = DetectResizeEdge(x, y, w, h, 10);
            ::GetCursorPos(&rw.dragStartScreen);
            rw.dragStartRect = rw.data.bounds;
            ::SetCapture(rw.hwnd);
            return 0;
        }

        case WM_LBUTTONUP:
            if (rw.dragging) {
                rw.dragging = false;
                ::ReleaseCapture();
                NotifyChanged();
            }
            return 0;

        case WM_CAPTURECHANGED:
            if (rw.dragging) {
                rw.dragging = false;
                NotifyChanged();
            }
            return 0;

        case WM_RBUTTONUP: {
            POINT pt = {};
            ::GetCursorPos(&pt);
            HMENU menu = ::CreatePopupMenu();
            if (menu) {
                ::AppendMenuW(menu, MF_STRING | (rw.data.clickThrough ? MF_CHECKED : 0),
                              kCtxToggleClickThrough, Tr(lang_, StrId::BtnClickThrough));
                ::AppendMenuW(menu, MF_STRING, kCtxCycleStyle, Tr(lang_, StrId::BtnStyleNext));
                ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                ::AppendMenuW(menu, MF_STRING, kCtxRemoveRegion, Tr(lang_, StrId::BtnDelete));
                ::SetForegroundWindow(rw.hwnd);
                UINT cmd = static_cast<UINT>(::TrackPopupMenu(
                    menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, rw.hwnd, nullptr));
                ::DestroyMenu(menu);
                std::string id = rw.data.id;
                if (cmd == kCtxToggleClickThrough) SetRegionClickThrough(id, !rw.data.clickThrough);
                else if (cmd == kCtxCycleStyle) CycleRegionStyle(id);
                else if (cmd == kCtxRemoveRegion) RemoveRegionVeil(id);
            }
            return 0;
        }

        default:
            return ::DefWindowProcW(rw.hwnd, msg, wp, lp);
    }
}

// ============================================================================
// Hold-to-Peek
// ============================================================================

void OverlayManager::SetPeekActive(bool active) {
    if (peekActive_ == active) return;
    peekActive_ = active;
    targetPeekMul_ = active ? 0.10f : 1.0f;
    EnsureOverlayAnimRunning();
}

// ============================================================================
// Full-Screen Multi-Monitor Animated Panic Veil (WDA_NONE)
// ============================================================================

void OverlayManager::TogglePanicVeil() {
    SetPanicVeil(!panicActive_);
}

void OverlayManager::SetPanicVeil(bool active) {
    RegisterOverlayClasses();
    if (active == panicActive_ && !panicAnimatingOut_) return;

    ::QueryPerformanceCounter(&panicAnimStart_);

    if (active) {
        CancelRegionSnip();
        CancelWindowPicker();
        panicActive_ = true;
        panicAnimatingOut_ = false;
        panicProgress_ = 0.05f;

        if (panicWindows_.empty()) {
            auto monitors = EnumerateMonitors();
            for (const auto& m : monitors) {
                auto pw = std::make_unique<PanicMonitorWindow>();
                pw->bounds = m.bounds;
                pw->dpi = m.dpi;
                int w = static_cast<int>(m.bounds.right - m.bounds.left);
                int h = static_cast<int>(m.bounds.bottom - m.bounds.top);
                pw->hwnd = ::CreateWindowExW(
                    WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                    kClsPanic, L"VEIL Panic",
                    WS_POPUP,
                    m.bounds.left, m.bounds.top, w, h,
                    nullptr, nullptr, hInst_, this);
                if (pw->hwnd) {
                    ::SetWindowLongPtrW(pw->hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
                    // Panic Veil MUST remain visible in OBS/Discord/Zoom!
                    SetWindowCaptureExclusion(pw->hwnd, false);
                    ::ShowWindow(pw->hwnd, SW_SHOW);
                    panicWindows_.push_back(std::move(pw));
                }
            }
        }
        if (!panicWindows_.empty()) {
            ::SetForegroundWindow(panicWindows_.front()->hwnd);
            ::SetTimer(panicWindows_.front()->hwnd, kPanicAnimTimerId, 16, nullptr);
            RenderPanicAll();
        }
    } else {
        panicActive_ = false;
        if (panicWindows_.empty()) return;
        panicAnimatingOut_ = true;
        ::SetTimer(panicWindows_.front()->hwnd, kPanicAnimTimerId, 16, nullptr);
    }
    NotifyChanged();
}

void OverlayManager::StepPanicAnimation() {
    LARGE_INTEGER now = {};
    ::QueryPerformanceCounter(&now);
    float elapsed = (perfFreq_.QuadPart > 0)
        ? static_cast<float>(now.QuadPart - panicAnimStart_.QuadPart) / static_cast<float>(perfFreq_.QuadPart)
        : kPanicAnimDurationSec;
    float t = std::clamp(elapsed / kPanicAnimDurationSec, 0.0f, 1.0f);

    if (panicActive_ && !panicAnimatingOut_) {
        panicProgress_ = EaseOutCubic(t);
        RenderPanicAll();
        if (t >= 1.0f && !panicWindows_.empty()) {
            ::KillTimer(panicWindows_.front()->hwnd, kPanicAnimTimerId);
        }
    } else if (panicAnimatingOut_) {
        panicProgress_ = 1.0f - EaseOutCubic(t);
        if (t >= 1.0f || panicProgress_ <= 0.01f) {
            panicAnimatingOut_ = false;
            panicProgress_ = 0.0f;
            for (auto& pw : panicWindows_) {
                if (pw && pw->hwnd && ::IsWindow(pw->hwnd)) {
                    ::KillTimer(pw->hwnd, kPanicAnimTimerId);
                    ::DestroyWindow(pw->hwnd);
                }
            }
            panicWindows_.clear();
        } else {
            RenderPanicAll();
        }
    }
}

void OverlayManager::RenderPanicAll() {
    BYTE alpha = static_cast<BYTE>(std::clamp(static_cast<int>(std::lround(panicProgress_ * 255.0f)), 10, 255));
    for (auto& pw : panicWindows_) {
        if (!pw || !pw->hwnd || !::IsWindow(pw->hwnd)) continue;
        int w = static_cast<int>(pw->bounds.right - pw->bounds.left);
        int h = static_cast<int>(pw->bounds.bottom - pw->bounds.top);
        if (!pw->surface.EnsureSize(engine_, w, h)) continue;

        float scale = static_cast<float>(pw->dpi) / 96.0f;
        if (auto* rt = pw->surface.BeginDraw()) {
            // Deep obsidian full-screen panic curtain with soft crimson-sapphire ambient aura
            ComPtr<ID2D1SolidColorBrush> bg;
            rt->CreateSolidColorBrush(ArgbToD2D(0xFA07090F), bg.Put());
            if (bg) rt->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(w), static_cast<float>(h)), bg.Get());

            float cx = static_cast<float>(w) * 0.5f;
            float cy = static_cast<float>(h) * 0.5f;

            D2D1_GRADIENT_STOP rStops[2] = {
                {0.0f, ArgbToD2D(0x285EA8FF)},
                {1.0f, ArgbToD2D(0x0007090F)}
            };
            ComPtr<ID2D1GradientStopCollection> rgsc;
            ComPtr<ID2D1RadialGradientBrush> rgrad;
            if (SUCCEEDED(rt->CreateGradientStopCollection(rStops, 2, rgsc.Put())) &&
                SUCCEEDED(rt->CreateRadialGradientBrush(
                    D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), 340.0f * scale, 220.0f * scale),
                    rgsc.Get(), rgrad.Put()))) {
                rt->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(w), static_cast<float>(h)), rgrad.Get());
            }

            float emblemSz = 68.0f * scale;
            DrawVeilEmblem(rt, D2D1::RectF(cx - emblemSz * 0.5f, cy - 86.0f * scale,
                                           cx + emblemSz * 0.5f, cy - 86.0f * scale + emblemSz), scale * 1.4f);

            auto titleFmt = engine_.CreateTextFormat(22.0f * scale, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                     DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            auto subFmt = engine_.CreateTextFormat(13.5f * scale, DWRITE_FONT_WEIGHT_REGULAR,
                                                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            ComPtr<ID2D1SolidColorBrush> titleBr, subBr;
            rt->CreateSolidColorBrush(ArgbToD2D(palette::kTextPrimary), titleBr.Put());
            rt->CreateSolidColorBrush(ArgbToD2D(palette::kTextSecondary), subBr.Put());

            std::wstring title = Tr(lang_, StrId::PanicTitle);
            std::wstring sub = Tr(lang_, StrId::PanicSubtitle);
            if (titleFmt && titleBr) {
                rt->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), titleFmt.Get(),
                              D2D1::RectF(cx - 380.0f * scale, cy + 4.0f * scale, cx + 380.0f * scale, cy + 42.0f * scale),
                              titleBr.Get());
            }
            if (subFmt && subBr) {
                rt->DrawTextW(sub.c_str(), static_cast<UINT32>(sub.size()), subFmt.Get(),
                              D2D1::RectF(cx - 420.0f * scale, cy + 44.0f * scale, cx + 420.0f * scale, cy + 74.0f * scale),
                              subBr.Get());
            }

            pw->surface.EndDrawAndPresent(pw->hwnd, pw->bounds.left, pw->bounds.top, alpha);
        }
    }
}

LRESULT CALLBACK OverlayManager::PanicWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* mgr = reinterpret_cast<OverlayManager*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (mgr) {
        if (msg == WM_TIMER && wp == kPanicAnimTimerId) {
            mgr->StepPanicAnimation();
            return 0;
        }
        if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
            mgr->SetPanicVeil(false);
            return 0;
        }
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// Region Snip Selector (WDA_EXCLUDEFROMCAPTURE — hidden from stream!)
// ============================================================================

void OverlayManager::StartRegionSnip(RegionCreatedCallback onComplete) {
    CancelWindowPicker();
    CancelRegionSnip();
    RegisterOverlayClasses();

    onSnipComplete_ = std::move(onComplete);
    snipVirtualRect_ = GetVirtualScreenRect();
    snipDragging_ = false;
    ::GetCursorPos(&snipCurr_);
    snipStart_ = snipCurr_;

    int w = static_cast<int>(snipVirtualRect_.right - snipVirtualRect_.left);
    int h = static_cast<int>(snipVirtualRect_.bottom - snipVirtualRect_.top);

    snipHwnd_ = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kClsSnip, L"VEIL Region Snip",
        WS_POPUP,
        snipVirtualRect_.left, snipVirtualRect_.top, w, h,
        nullptr, nullptr, hInst_, this);
    if (!snipHwnd_) return;

    ::SetWindowLongPtrW(snipHwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    // Interactive snip UI is ALWAYS excluded from OBS/Discord/Zoom capture
    SetWindowCaptureExclusion(snipHwnd_, true);
    ::ShowWindow(snipHwnd_, SW_SHOW);
    ::SetForegroundWindow(snipHwnd_);
    ::SetCapture(snipHwnd_);
    RenderSnipOverlay();
}

void OverlayManager::CancelRegionSnip() {
    if (snipHwnd_) {
        ::ReleaseCapture();
        if (::IsWindow(snipHwnd_)) ::DestroyWindow(snipHwnd_);
        snipHwnd_ = nullptr;
    }
    snipSurface_.Release();
    snipDragging_ = false;
    onSnipComplete_ = nullptr;
}

void OverlayManager::RenderSnipOverlay() {
    if (!snipHwnd_ || !::IsWindow(snipHwnd_)) return;
    int w = static_cast<int>(snipVirtualRect_.right - snipVirtualRect_.left);
    int h = static_cast<int>(snipVirtualRect_.bottom - snipVirtualRect_.top);
    if (!snipSurface_.EnsureSize(engine_, w, h)) return;

    float scale = static_cast<float>(GetSystemDpiSafe()) / 96.0f;

    if (auto* rt = snipSurface_.BeginDraw()) {
        // Translucent dark scrim
        ComPtr<ID2D1SolidColorBrush> scrim;
        rt->CreateSolidColorBrush(D2D1::ColorF(0.03f, 0.05f, 0.09f, 0.52f), scrim.Put());
        if (scrim) rt->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(w), static_cast<float>(h)), scrim.Get());

        float cx = static_cast<float>(snipCurr_.x - snipVirtualRect_.left);
        float cy = static_cast<float>(snipCurr_.y - snipVirtualRect_.top);

        // Live crosshair lines
        ComPtr<ID2D1SolidColorBrush> guideBr;
        rt->CreateSolidColorBrush(ArgbToD2D(0x665EA8FF), guideBr.Put());
        if (guideBr) {
            rt->DrawLine(D2D1::Point2F(cx, 0), D2D1::Point2F(cx, static_cast<float>(h)), guideBr.Get(), 1.0f);
            rt->DrawLine(D2D1::Point2F(0, cy), D2D1::Point2F(static_cast<float>(w), cy), guideBr.Get(), 1.0f);
        }

        // Active selection rectangle
        if (snipDragging_) {
            float sx = static_cast<float>(snipStart_.x - snipVirtualRect_.left);
            float sy = static_cast<float>(snipStart_.y - snipVirtualRect_.top);
            D2D1_RECT_F sel = D2D1::RectF(std::min(sx, cx), std::min(sy, cy), std::max(sx, cx), std::max(sy, cy));
            ComPtr<ID2D1SolidColorBrush> fillBr, rimBr;
            rt->CreateSolidColorBrush(ArgbToD2D(0x305EA8FF), fillBr.Put());
            rt->CreateSolidColorBrush(ArgbToD2D(palette::kAccentBlue), rimBr.Put());
            if (fillBr) rt->FillRectangle(sel, fillBr.Get());
            if (rimBr) rt->DrawRectangle(sel, rimBr.Get(), 2.0f * scale);

            int sw = static_cast<int>(std::round(sel.right - sel.left));
            int sh = static_cast<int>(std::round(sel.bottom - sel.top));
            wchar_t dimBuf[48];
            std::swprintf(dimBuf, 48, L"%d \u00D7 %d px", sw, sh);
            D2D1_RECT_F dimRc = D2D1::RectF(sel.left, std::max(8.0f, sel.top - 30.0f * scale),
                                            sel.left + 116.0f * scale, std::max(34.0f, sel.top - 4.0f * scale));
            DrawGlassCard(rt, dimRc, 6.0f * scale, 0xE60B101B, palette::kAccentBlue, 1.0f);
            auto fmt = engine_.CreateTextFormat(11.5f * scale, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
            ComPtr<ID2D1SolidColorBrush> txtBr;
            rt->CreateSolidColorBrush(ArgbToD2D(palette::kTextPrimary), txtBr.Put());
            if (fmt && txtBr) rt->DrawTextW(dimBuf, static_cast<UINT32>(std::wcslen(dimBuf)), fmt.Get(), dimRc, txtBr.Get());
        }

        // Floating top instruction banner on primary monitor
        auto monitors = EnumerateMonitors();
        RECT pri = monitors.front().bounds;
        for (const auto& m : monitors) {
            if (m.isPrimary) { pri = m.bounds; break; }
        }
        float bW = 460.0f * scale;
        float bH = 38.0f * scale;
        float bX = static_cast<float>((pri.left + pri.right) / 2 - snipVirtualRect_.left) - bW * 0.5f;
        float bY = static_cast<float>(pri.top - snipVirtualRect_.top) + 28.0f * scale;
        D2D1_RECT_F banner = D2D1::RectF(bX, bY, bX + bW, bY + bH);
        DrawGlassCard(rt, banner, bH * 0.5f, 0xEB0B101B, palette::kAccentBlue, 1.3f);
        auto bFmt = engine_.CreateTextFormat(12.5f * scale, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                             DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        ComPtr<ID2D1SolidColorBrush> bTxt;
        rt->CreateSolidColorBrush(ArgbToD2D(palette::kTextPrimary), bTxt.Put());
        std::wstring hint = Tr(lang_, StrId::RegionSnipHint);
        if (bFmt && bTxt) rt->DrawTextW(hint.c_str(), static_cast<UINT32>(hint.size()), bFmt.Get(), banner, bTxt.Get());

        snipSurface_.EndDrawAndPresent(snipHwnd_, snipVirtualRect_.left, snipVirtualRect_.top, 255);
    }
}

LRESULT CALLBACK OverlayManager::SnipWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* mgr = reinterpret_cast<OverlayManager*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return mgr ? mgr->HandleSnipMsg(msg, wp, lp) : ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT OverlayManager::HandleSnipMsg(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                CancelRegionSnip();
                return 0;
            }
            break;
        case WM_RBUTTONUP:
            CancelRegionSnip();
            return 0;
        case WM_CAPTURECHANGED:
            if (reinterpret_cast<HWND>(lp) != snipHwnd_) {
                CancelRegionSnip();
                return 0;
            }
            break;
        case WM_LBUTTONDOWN:
            ::GetCursorPos(&snipStart_);
            snipCurr_ = snipStart_;
            snipDragging_ = true;
            RenderSnipOverlay();
            return 0;
        case WM_MOUSEMOVE:
            ::GetCursorPos(&snipCurr_);
            RenderSnipOverlay();
            return 0;
        case WM_LBUTTONUP:
            if (snipDragging_) {
                ::GetCursorPos(&snipCurr_);
                RECT sel = {
                    std::min(snipStart_.x, snipCurr_.x),
                    std::min(snipStart_.y, snipCurr_.y),
                    std::max(snipStart_.x, snipCurr_.x),
                    std::max(snipStart_.y, snipCurr_.y)
                };
                auto cb = std::move(onSnipComplete_);
                CancelRegionSnip();
                if ((sel.right - sel.left) >= 32 && (sel.bottom - sel.top) >= 24) {
                    PinnedRegion reg;
                    reg.bounds = ClampRectToVirtualScreen(sel, 90, 60);
                    reg.useDefaultStyle = true;
                    reg.style = defaultStyle_.style;
                    reg.customColor = defaultStyle_.primaryColor;
                    reg.opacity = defaultStyle_.opacity;
                    reg.cornerRadius = defaultStyle_.cornerRadius;
                    std::string id = AddRegionVeil(reg);
                    reg.id = id;
                    if (cb) cb(reg);
                }
                return 0;
            }
            break;
        default:
            break;
    }
    return ::DefWindowProcW(snipHwnd_, msg, wp, lp);
}

// ============================================================================
// Window Crosshair Picker (WDA_EXCLUDEFROMCAPTURE — hidden from stream!)
// ============================================================================

void OverlayManager::StartWindowPicker(WindowPickedCallback onPicked) {
    CancelRegionSnip();
    CancelWindowPicker();
    RegisterOverlayClasses();

    onWindowPicked_ = std::move(onPicked);
    pickerVirtualRect_ = GetVirtualScreenRect();
    pickerHoverTarget_ = nullptr;
    pickerHoverRect_ = {};
    pickerAnimInit_ = false;
    pickerHoverLabel_.clear();

    int w = static_cast<int>(pickerVirtualRect_.right - pickerVirtualRect_.left);
    int h = static_cast<int>(pickerVirtualRect_.bottom - pickerVirtualRect_.top);

    pickerHwnd_ = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kClsPicker, L"VEIL Window Picker",
        WS_POPUP,
        pickerVirtualRect_.left, pickerVirtualRect_.top, w, h,
        nullptr, nullptr, hInst_, this);
    if (!pickerHwnd_) return;

    ::SetWindowLongPtrW(pickerHwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowCaptureExclusion(pickerHwnd_, true);
    ::ShowWindow(pickerHwnd_, SW_SHOW);
    ::SetForegroundWindow(pickerHwnd_);
    ::SetCapture(pickerHwnd_);
    RenderPickerOverlay();
}

void OverlayManager::CancelWindowPicker() {
    if (pickerHwnd_) {
        ::ReleaseCapture();
        if (::IsWindow(pickerHwnd_)) ::DestroyWindow(pickerHwnd_);
        pickerHwnd_ = nullptr;
    }
    pickerSurface_.Release();
    pickerHoverTarget_ = nullptr;
    onWindowPicked_ = nullptr;
}

void OverlayManager::RenderPickerOverlay() {
    if (!pickerHwnd_ || !::IsWindow(pickerHwnd_)) return;
    int w = static_cast<int>(pickerVirtualRect_.right - pickerVirtualRect_.left);
    int h = static_cast<int>(pickerVirtualRect_.bottom - pickerVirtualRect_.top);
    if (!pickerSurface_.EnsureSize(engine_, w, h)) return;

    float scale = static_cast<float>(GetSystemDpiSafe()) / 96.0f;

    if (auto* rt = pickerSurface_.BeginDraw()) {
        // Very light scrim so user clearly sees windows beneath
        ComPtr<ID2D1SolidColorBrush> scrim;
        rt->CreateSolidColorBrush(D2D1::ColorF(0.03f, 0.05f, 0.09f, 0.24f), scrim.Put());
        if (scrim) rt->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(w), static_cast<float>(h)), scrim.Get());

        if (pickerHoverTarget_) {
            D2D1_RECT_F hr = D2D1::RectF(
                pickerAnimL_ - static_cast<float>(pickerVirtualRect_.left),
                pickerAnimT_ - static_cast<float>(pickerVirtualRect_.top),
                pickerAnimR_ - static_cast<float>(pickerVirtualRect_.left),
                pickerAnimB_ - static_cast<float>(pickerVirtualRect_.top));

            ComPtr<ID2D1SolidColorBrush> fillBr, rimBr;
            rt->CreateSolidColorBrush(ArgbToD2D(0x285EA8FF), fillBr.Put());
            rt->CreateSolidColorBrush(ArgbToD2D(palette::kAccentBlue), rimBr.Put());
            D2D1_ROUNDED_RECT hrr = D2D1::RoundedRect(hr, 10.0f * scale, 10.0f * scale);
            if (fillBr) rt->FillRoundedRectangle(hrr, fillBr.Get());
            if (rimBr) rt->DrawRoundedRectangle(hrr, rimBr.Get(), 3.0f * scale);

            if (!pickerHoverLabel_.empty()) {
                float pw = std::min(420.0f * scale, std::max(180.0f * scale, hr.right - hr.left - 16.0f));
                float ph = 30.0f * scale;
                float px = std::clamp(hr.left + 12.0f * scale, 8.0f, static_cast<float>(w) - pw - 8.0f);
                float py = std::clamp(hr.top + 12.0f * scale, 8.0f, static_cast<float>(h) - ph - 8.0f);
                D2D1_RECT_F pill = D2D1::RectF(px, py, px + pw, py + ph);
                DrawGlassCard(rt, pill, 8.0f * scale, 0xEC0B101B, palette::kAccentBlue, 1.2f);
                auto fmt = engine_.CreateTextFormat(12.0f * scale, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                ComPtr<ID2D1SolidColorBrush> txt;
                rt->CreateSolidColorBrush(ArgbToD2D(palette::kTextPrimary), txt.Put());
                if (fmt && txt) {
                    D2D1_RECT_F tr = D2D1::RectF(pill.left + 10.0f * scale, pill.top, pill.right - 10.0f * scale, pill.bottom);
                    rt->DrawTextW(pickerHoverLabel_.c_str(), static_cast<UINT32>(pickerHoverLabel_.size()), fmt.Get(), tr, txt.Get());
                }
            }
        }

        // Top hint banner
        auto monitors = EnumerateMonitors();
        RECT pri = monitors.front().bounds;
        for (const auto& m : monitors) {
            if (m.isPrimary) { pri = m.bounds; break; }
        }
        float bW = 480.0f * scale;
        float bH = 38.0f * scale;
        float bX = static_cast<float>((pri.left + pri.right) / 2 - pickerVirtualRect_.left) - bW * 0.5f;
        float bY = static_cast<float>(pri.top - pickerVirtualRect_.top) + 28.0f * scale;
        D2D1_RECT_F banner = D2D1::RectF(bX, bY, bX + bW, bY + bH);
        DrawGlassCard(rt, banner, bH * 0.5f, 0xEB0B101B, palette::kAccentViolet, 1.3f);
        auto bFmt = engine_.CreateTextFormat(12.5f * scale, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                             DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        ComPtr<ID2D1SolidColorBrush> bTxt;
        rt->CreateSolidColorBrush(ArgbToD2D(palette::kTextPrimary), bTxt.Put());
        std::wstring hint = Tr(lang_, StrId::WindowPickerHint);
        if (bFmt && bTxt) rt->DrawTextW(hint.c_str(), static_cast<UINT32>(hint.size()), bFmt.Get(), banner, bTxt.Get());

        pickerSurface_.EndDrawAndPresent(pickerHwnd_, pickerVirtualRect_.left, pickerVirtualRect_.top, 255);
    }
}

LRESULT CALLBACK OverlayManager::PickerWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* mgr = reinterpret_cast<OverlayManager*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return mgr ? mgr->HandlePickerMsg(msg, wp, lp) : ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT OverlayManager::HandlePickerMsg(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                CancelWindowPicker();
                return 0;
            }
            break;
        case WM_RBUTTONUP:
            CancelWindowPicker();
            return 0;
        case WM_CAPTURECHANGED:
            if (reinterpret_cast<HWND>(lp) != pickerHwnd_) {
                CancelWindowPicker();
                return 0;
            }
            break;
        case WM_MOUSEMOVE: {
            POINT pt = {};
            ::GetCursorPos(&pt);
            HWND hit = FindTargetWindowAtPoint(pt);
            if (hit != pickerHoverTarget_) {
                pickerHoverTarget_ = hit;
                if (hit) {
                    WindowInfo info;
                    WindowTracker::QueryWindowInfo(hit, info);
                    pickerHoverRect_ = info.bounds;
                    if (!pickerAnimInit_) {
                        pickerAnimL_ = static_cast<float>(info.bounds.left);
                        pickerAnimT_ = static_cast<float>(info.bounds.top);
                        pickerAnimR_ = static_cast<float>(info.bounds.right);
                        pickerAnimB_ = static_cast<float>(info.bounds.bottom);
                        pickerAnimInit_ = true;
                    } else {
                        EnsureOverlayAnimRunning();
                    }
                    pickerHoverLabel_ = info.processNameW.empty()
                        ? info.titleW
                        : (info.processNameW + L"  —  " + info.titleW);
                } else {
                    pickerHoverRect_ = {};
                    pickerAnimInit_ = false;
                    pickerHoverLabel_.clear();
                }
                RenderPickerOverlay();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            HWND chosen = pickerHoverTarget_;
            auto cb = std::move(onWindowPicked_);
            CancelWindowPicker();
            if (chosen && ::IsWindow(chosen)) {
                AddWindowShield(chosen, nullptr, false);
                if (cb) cb(chosen);
            }
            return 0;
        }
        default:
            break;
    }
    return ::DefWindowProcW(pickerHwnd_, msg, wp, lp);
}

void OverlayManager::ClearAllOverlays() {
    SetPanicVeil(false);
    ClearAllWindowShields();
    ClearAllRegionVeils();
}

int OverlayManager::TotalActiveCount() const noexcept {
    return static_cast<int>(shields_.size() + regions_.size()) + (panicActive_ ? 1 : 0);
}

} // namespace veil
