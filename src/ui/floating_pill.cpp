#include "ui/floating_pill.h"

#include <cstdio>

namespace veil {

namespace {

constexpr const wchar_t* kClsFloatingPill = L"VEIL_FloatingPill";
constexpr UINT_PTR kTimerPillAnim = 911;

bool PtIn(D2D1_RECT_F r, float x, float y) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

} // namespace

FloatingPill::FloatingPill(D2DEngine& engine) : engine_(engine) {
    ::QueryPerformanceFrequency(&perfFreq_);
    ::QueryPerformanceCounter(&lastTick_);
}

bool FloatingPill::Create(
    HINSTANCE hInst,
    Lang lang,
    int uiScalePercent,
    bool excludeFromCapture,
    int savedX,
    int savedY,
    FloatingPillCallbacks callbacks) {
    Destroy();
    lang_ = lang;
    uiScalePercent_ = ClampUiScalePercent(uiScalePercent);
    excludeFromCapture_ = excludeFromCapture;
    cb_ = std::move(callbacks);

    WNDCLASSEXW wc = {};
    if (!::GetClassInfoExW(hInst, kClsFloatingPill, &wc)) {
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hInst;
        wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClsFloatingPill;
        ::RegisterClassExW(&wc);
    }

    dpi_ = GetSystemDpiSafe();
    int w = 0, h = 0;
    ComputeDimensions(w, h);

    // Anchor nicely to top-right work area on first run
    auto monitors = EnumerateMonitors();
    RECT work = monitors.front().workArea;
    for (const auto& m : monitors) {
        if (m.isPrimary) {
            work = m.workArea;
            dpi_ = m.dpi;
            break;
        }
    }
    ComputeDimensions(w, h);

    if (savedX < 0 || savedY < 0) {
        posX_ = work.right - w - 24;
        posY_ = work.top + 20;
    } else {
        RECT clamped = ClampRectToNearestMonitor(RECT{savedX, savedY, savedX + w, savedY + h}, true, w, h);
        posX_ = clamped.left;
        posY_ = clamped.top;
    }

    hwnd_ = ::CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kClsFloatingPill, L"VEIL Floating Pill",
        WS_POPUP,
        posX_, posY_, w, h,
        nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;

    SetWindowCaptureExclusion(hwnd_, excludeFromCapture_);
    Render();
    return true;
}

void FloatingPill::Destroy() {
    if (hwnd_) {
        ::KillTimer(hwnd_, kTimerPillAnim);
        animRunning_ = false;
        if (::IsWindow(hwnd_)) ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    surface_.Release();
}

void FloatingPill::SetVisible(bool visible) {
    if (!hwnd_ || !::IsWindow(hwnd_)) return;
    ::ShowWindow(hwnd_, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (visible) Render();
}

bool FloatingPill::IsVisible() const noexcept {
    return hwnd_ != nullptr && ::IsWindow(hwnd_) && ::IsWindowVisible(hwnd_) != FALSE;
}

void FloatingPill::SetLanguage(Lang lang) {
    lang_ = lang;
    Render();
}

void FloatingPill::SetUiScale(int uiScalePercent) {
    uiScalePercent_ = ClampUiScalePercent(uiScalePercent);
    if (hwnd_) {
        int w = 0, h = 0;
        ComputeDimensions(w, h);
        RECT clamped = ClampRectToNearestMonitor(RECT{posX_, posY_, posX_ + w, posY_ + h}, true, w, h);
        posX_ = clamped.left;
        posY_ = clamped.top;
    }
    Render();
}

void FloatingPill::SetCaptureExcluded(bool exclude) {
    excludeFromCapture_ = exclude;
    if (hwnd_) SetWindowCaptureExclusion(hwnd_, exclude);
}

void FloatingPill::UpdateStatus(int activeShieldCount, bool panicActive, bool desktopIconsHidden) {
    activeShields_ = activeShieldCount;
    panicActive_ = panicActive;
    presentationActive_ = desktopIconsHidden;
    if (IsVisible()) {
        EnsureAnimRunning();
    } else {
        panicAnim_ = panicActive_ ? 1.0f : 0.0f;
        presentAnim_ = presentationActive_ ? 1.0f : 0.0f;
    }
    Render();
}

void FloatingPill::EnsureAnimRunning() {
    if (!hwnd_ || !::IsWindow(hwnd_) || animRunning_) return;
    ::QueryPerformanceCounter(&lastTick_);
    ::SetTimer(hwnd_, kTimerPillAnim, 16, nullptr);
    animRunning_ = true;
}

void FloatingPill::StepAnim() {
    LARGE_INTEGER now = {};
    ::QueryPerformanceCounter(&now);
    float dt = (perfFreq_.QuadPart > 0)
        ? static_cast<float>(now.QuadPart - lastTick_.QuadPart) / static_cast<float>(perfFreq_.QuadPart)
        : 0.016f;
    lastTick_ = now;
    dt = std::clamp(dt, 0.002f, 0.05f);

    bool any = false;
    for (int i = 0; i < 5; ++i) {
        float target = (hoverBtn_ == (i + 1)) ? 1.0f : 0.0f;
        if (SmoothToward(btnHover_[i], target, dt, 18.0f, 0.005f)) any = true;
    }
    if (SmoothToward(panicAnim_, panicActive_ ? 1.0f : 0.0f, dt, 18.0f, 0.005f)) any = true;
    if (SmoothToward(presentAnim_, presentationActive_ ? 1.0f : 0.0f, dt, 18.0f, 0.005f)) any = true;

    if (!any) {
        if (hwnd_) ::KillTimer(hwnd_, kTimerPillAnim);
        animRunning_ = false;
    } else {
        Render();
    }
}

void FloatingPill::ComputeDimensions(int& outW, int& outH) const {
    float s = EffectiveScale(dpi_, uiScalePercent_);
    outW = std::max(240, static_cast<int>(std::lround(332.0f * s)));
    outH = std::max(34, static_cast<int>(std::lround(44.0f * s)));
}

int FloatingPill::HitTestButton(float x, float y) const {
    if (PtIn(rcBadge_, x, y))   return 1;
    if (PtIn(rcPanic_, x, y))   return 2;
    if (PtIn(rcPresent_, x, y)) return 3;
    if (PtIn(rcRegion_, x, y))  return 4;
    if (PtIn(rcPick_, x, y))    return 5;
    return 0;
}

void FloatingPill::Render() {
    if (!hwnd_ || !::IsWindow(hwnd_)) return;
    int w = 0, h = 0;
    ComputeDimensions(w, h);
    if (!surface_.EnsureSize(engine_, w, h)) return;

    float fw = static_cast<float>(w);
    float fh = static_cast<float>(h);
    float s = EffectiveScale(dpi_, uiScalePercent_);

    auto* rt = surface_.BeginDraw();
    if (!rt) return;

    // Outer Noir Glass capsule
    D2D1_RECT_F outer = D2D1::RectF(1.0f, 1.0f, fw - 1.0f, fh - 1.0f);
    uint32_t rimCol = LerpArgb(0x555EA8FF, palette::kDangerRose, panicAnim_);
    DrawGlassCard(rt, outer, (fh - 2.0f) * 0.5f, 0xEE0B101A, rimCol, 1.35f);

    float padX = 8.0f * s;
    float btnH = fh - 12.0f * s;
    float btnY = 6.0f * s;
    float gap = 5.0f * s;

    // 1. Studio emblem + active count badge
    float badgeW = 58.0f * s;
    rcBadge_ = D2D1::RectF(padX, btnY, padX + badgeW, btnY + btnH);
    DrawGlassCard(rt, rcBadge_, btnH * 0.5f,
                  LerpArgb(0xFF131A28, 0xFF1D273B, btnHover_[0]),
                  activeShields_ > 0 ? 0x885EA8FF : palette::kBorderSubtle, 1.0f);

    float embSz = 18.0f * s;
    DrawVeilEmblem(rt, D2D1::RectF(rcBadge_.left + 7.0f * s, (fh - embSz) * 0.5f,
                                   rcBadge_.left + 7.0f * s + embSz, (fh + embSz) * 0.5f), s * 0.65f);

    std::wstring cntStr = std::to_wstring(activeShields_);
    auto cntFmt = engine_.CreateTextFormat(11.5f * s, DWRITE_FONT_WEIGHT_BOLD,
                                           DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
    ComPtr<ID2D1SolidColorBrush> cntBr;
    rt->CreateSolidColorBrush(ArgbToD2D(activeShields_ > 0 ? palette::kAccentBlue : palette::kTextSecondary), cntBr.Put());
    if (cntFmt && cntBr) {
        rt->DrawTextW(cntStr.c_str(), static_cast<UINT32>(cntStr.size()), cntFmt.Get(),
                      D2D1::RectF(rcBadge_.left + 26.0f * s, rcBadge_.top, rcBadge_.right - 4.0f * s, rcBadge_.bottom),
                      cntBr.Get());
    }

    // 2. Action buttons distributed evenly
    float avail = (fw - padX) - (rcBadge_.right + gap);
    float bW = (avail - gap * 3.0f) / 4.0f;
    float x = rcBadge_.right + gap;

    rcPanic_   = D2D1::RectF(x, btnY, x + bW, btnY + btnH); x += bW + gap;
    rcPresent_ = D2D1::RectF(x, btnY, x + bW, btnY + btnH); x += bW + gap;
    rcRegion_  = D2D1::RectF(x, btnY, x + bW, btnY + btnH); x += bW + gap;
    rcPick_    = D2D1::RectF(x, btnY, x + bW, btnY + btnH);

    DrawPillButton(rt, engine_, rcPanic_, Tr(lang_, StrId::PillPanic), s,
                   hoverBtn_ == 2, panicActive_, palette::kDangerRose, panicActive_, 9.8f, btnHover_[1]);
    DrawPillButton(rt, engine_, rcPresent_, Tr(lang_, StrId::PillPresent), s,
                   hoverBtn_ == 3, presentationActive_, palette::kSuccessGreen, presentationActive_, 9.8f, btnHover_[2]);
    DrawPillButton(rt, engine_, rcRegion_, Tr(lang_, StrId::PillRegion), s,
                   hoverBtn_ == 4, false, palette::kAccentBlue, false, 9.8f, btnHover_[3]);
    DrawPillButton(rt, engine_, rcPick_, Tr(lang_, StrId::PillPick), s,
                   hoverBtn_ == 5, false, palette::kAccentViolet, false, 9.8f, btnHover_[4]);

    surface_.EndDrawAndPresent(hwnd_, posX_, posY_, 255);
}

LRESULT CALLBACK FloatingPill::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* self = reinterpret_cast<FloatingPill*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMsg(msg, wp, lp) : ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT FloatingPill::HandleMsg(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == kTimerPillAnim) {
                StepAnim();
                return 0;
            }
            break;

        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            int w = 0, h = 0;
            ComputeDimensions(w, h);
            RECT cl = ClampRectToNearestMonitor(RECT{posX_, posY_, posX_ + w, posY_ + h}, true, w, h);
            posX_ = cl.left;
            posY_ = cl.top;
            Render();
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (dragging_) {
                POINT pt = {};
                ::GetCursorPos(&pt);
                int dx = pt.x - dragStartCursor_.x;
                int dy = pt.y - dragStartCursor_.y;
                if (std::abs(dx) > 4 || std::abs(dy) > 4) movedDuringDrag_ = true;
                if (movedDuringDrag_) {
                    int w = 0, h = 0;
                    ComputeDimensions(w, h);
                    RECT nr = {dragStartPos_.x + dx, dragStartPos_.y + dy,
                               dragStartPos_.x + dx + w, dragStartPos_.y + dy + h};
                    RECT cl = ClampRectToVirtualScreen(nr, w, h);
                    posX_ = cl.left;
                    posY_ = cl.top;
                    Render();
                }
                return 0;
            }
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            int hit = HitTestButton(x, y);
            if (hit != hoverBtn_) {
                hoverBtn_ = hit;
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd_, 0};
                ::TrackMouseEvent(&tme);
                EnsureAnimRunning();
                Render();
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            if (hoverBtn_ != 0) {
                hoverBtn_ = 0;
                EnsureAnimRunning();
                Render();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            dragging_ = true;
            movedDuringDrag_ = false;
            ::GetCursorPos(&dragStartCursor_);
            dragStartPos_ = {posX_, posY_};
            ::SetCapture(hwnd_);
            return 0;
        }

        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                ::SetCursor(::LoadCursorW(nullptr, hoverBtn_ != 0 ? IDC_HAND : IDC_SIZEALL));
                return TRUE;
            }
            break;

        case WM_CAPTURECHANGED:
            dragging_ = false;
            movedDuringDrag_ = false;
            return 0;

        case WM_LBUTTONUP: {
            if (dragging_) {
                dragging_ = false;
                ::ReleaseCapture();
                if (movedDuringDrag_) {
                    int w = 0, h = 0;
                    ComputeDimensions(w, h);
                    RECT cl = ClampRectToNearestMonitor(RECT{posX_, posY_, posX_ + w, posY_ + h}, true, w, h);
                    posX_ = cl.left;
                    posY_ = cl.top;
                    Render();
                    if (cb_.onPositionChanged) cb_.onPositionChanged(posX_, posY_);
                    return 0;
                }
            }
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            int hit = HitTestButton(x, y);
            if (hit == 1 && cb_.onOpenStudio)         cb_.onOpenStudio();
            else if (hit == 2 && cb_.onTogglePanic)   cb_.onTogglePanic();
            else if (hit == 3 && cb_.onTogglePresentation) cb_.onTogglePresentation();
            else if (hit == 4 && cb_.onStartRegionSnip)    cb_.onStartRegionSnip();
            else if (hit == 5 && cb_.onStartWindowPicker)  cb_.onStartWindowPicker();
            return 0;
        }

        default:
            break;
    }
    return ::DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace veil
