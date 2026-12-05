#include "ui/themed_dialogs.h"
#include "core/desktop_ops.h"

#include <cmath>
#include <vector>

namespace veil {

namespace {

constexpr const wchar_t* kClsConfirmDlg = L"VEIL_ConfirmDialog";
constexpr const wchar_t* kClsColorDlg   = L"VEIL_HsvColorDialog";
constexpr const wchar_t* kClsRuleDlg    = L"VEIL_RuleEditorDialog";
constexpr UINT_PTR kCaretTimerId        = 701;

bool PtInRectF(D2D1_RECT_F r, float x, float y) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

RECT CenterRectOverParent(HWND parent, int w, int h) {
    RECT base = {};
    if (parent && ::IsWindow(parent) && ::IsWindowVisible(parent)) {
        ::GetWindowRect(parent, &base);
    } else {
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        POINT pt = {};
        ::GetCursorPos(&pt);
        HMONITOR mon = ::MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        if (mon && ::GetMonitorInfoW(mon, &mi)) base = mi.rcWork;
        else base = {0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN)};
    }
    int cx = (base.left + base.right) / 2;
    int cy = (base.top + base.bottom) / 2;
    return ClampRectToNearestMonitor(RECT{cx - w / 2, cy - h / 2, cx - w / 2 + w, cy - h / 2 + h}, true, w, h);
}

template <typename StateT>
void RunModalLoop(HWND parent, HWND dlg, StateT& state) {
    bool reEnableParent = false;
    if (parent && ::IsWindow(parent) && ::IsWindowEnabled(parent)) {
        ::EnableWindow(parent, FALSE);
        reEnableParent = true;
    }
    ::ShowWindow(dlg, SW_SHOW);
    ::SetForegroundWindow(dlg);

    FramePacer pacer;
    MSG msg = {};
    while (!state.done && ::IsWindow(dlg)) {
        if (!state.IsAnimating()) {
            pacer.Reset();
            BOOL gm = ::GetMessageW(&msg, nullptr, 0, 0);
            if (gm <= 0) {
                if (gm == 0) ::PostQuitMessage(static_cast<int>(msg.wParam));
                break;
            }
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        } else {
            bool quitReceived = false;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    ::PostQuitMessage(static_cast<int>(msg.wParam));
                    quitReceived = true;
                    break;
                }
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
                if (state.done || !::IsWindow(dlg)) break;
            }
            if (quitReceived || state.done || !::IsWindow(dlg)) break;

            if (state.IsAnimating()) {
                float dt = pacer.WaitNextFrame(dlg);
                state.TickFrame(dlg, dt);
            }
        }
    }

    if (reEnableParent && ::IsWindow(parent)) {
        ::EnableWindow(parent, TRUE);
        ::SetForegroundWindow(parent);
    }
    if (::IsWindow(dlg)) {
        ::DestroyWindow(dlg);
    }
}

// ============================================================================
// 1. Confirm Dialog
// ============================================================================

struct ConfirmDlgState {
    D2DEngine* engine = nullptr;
    HwndCanvas canvas;
    Lang lang = Lang::TR;
    float scale = 1.0f;
    std::wstring title;
    std::wstring body;
    bool danger = false;
    bool done = false;
    bool accepted = false;
    int hoverBtn = 0; // 1=Cancel, 2=Confirm
    float hoverAnim[2] = {};
    bool animRunning = false;
    bool mouseTracked = false;
    D2D1_RECT_F rcCancel = {};
    D2D1_RECT_F rcConfirm = {};

    bool IsAnimating() const noexcept { return animRunning; }
    void StartAnim() noexcept { animRunning = true; }

    void TickFrame(HWND hwnd, float dtSec) {
        if (!animRunning) return;
        float dt = std::clamp(dtSec, 0.0005f, 0.05f);
        bool any = false;
        if (SmoothToward(hoverAnim[0], hoverBtn == 1 ? 1.0f : 0.0f, dt, 20.0f, 0.004f)) any = true;
        if (SmoothToward(hoverAnim[1], hoverBtn == 2 ? 1.0f : 0.0f, dt, 20.0f, 0.004f)) any = true;
        Paint(hwnd);
        ::ValidateRect(hwnd, nullptr);
        if (!any) animRunning = false;
    }

    void Paint(HWND hwnd) {
        RECT cr = {};
        ::GetClientRect(hwnd, &cr);
        int w = std::max(1, static_cast<int>(cr.right - cr.left));
        int h = std::max(1, static_cast<int>(cr.bottom - cr.top));
        if (!canvas.EnsureTarget(*engine, hwnd, w, h)) return;
        auto* rt = canvas.BeginDraw();
        if (!rt) return;

        float fw = static_cast<float>(w);
        float fh = static_cast<float>(h);
        float s = scale;
        rt->Clear(ArgbToD2D(palette::kBgElevated));

        // Top accent glow line
        uint32_t accent = danger ? palette::kDangerRose : palette::kAccentBlue;
        auto accentBr = engine->GetSolidBrush(rt, accent);
        auto titleBr = engine->GetSolidBrush(rt, palette::kTextPrimary);
        auto bodyBr = engine->GetSolidBrush(rt, palette::kTextSecondary);
        if (accentBr) {
            rt->FillRectangle(D2D1::RectF(0, 0, fw, 3.0f * s), accentBr.Get());
        }

        auto titleFmt = engine->CreateTextFormat(15.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                 DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        auto bodyFmt = engine->CreateTextFormat(13.0f * s, DWRITE_FONT_WEIGHT_REGULAR,
                                                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, false, true);

        float pad = 22.0f * s;
        if (titleFmt && titleBr) {
            rt->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), titleFmt.Get(),
                          D2D1::RectF(pad, 18.0f * s, fw - pad, 46.0f * s), titleBr.Get());
        }
        if (bodyFmt && bodyBr) {
            rt->DrawTextW(body.c_str(), static_cast<UINT32>(body.size()), bodyFmt.Get(),
                          D2D1::RectF(pad, 56.0f * s, fw - pad, fh - 66.0f * s), bodyBr.Get());
        }

        float btnW = 96.0f * s;
        float btnH = 34.0f * s;
        float btnY = fh - pad - btnH;
        rcConfirm = D2D1::RectF(fw - pad - btnW, btnY, fw - pad, btnY + btnH);
        rcCancel  = D2D1::RectF(rcConfirm.left - 10.0f * s - btnW, btnY, rcConfirm.left - 10.0f * s, btnY + btnH);

        DrawPillButton(rt, *engine, rcCancel, Tr(lang, StrId::BtnCancel), s, hoverBtn == 1, false, palette::kAccentBlue, false, 12.0f, hoverAnim[0]);
        DrawPillButton(rt, *engine, rcConfirm, Tr(lang, danger ? StrId::BtnDelete : StrId::BtnOk), s, hoverBtn == 2, true, accent, true, 12.0f, hoverAnim[1]);

        canvas.EndDraw();
    }
};

LRESULT CALLBACK ConfirmDlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* st = reinterpret_cast<ConfirmDlgState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!st) return ::DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_NCCALCSIZE:
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            ::BeginPaint(hwnd, &ps);
            st->Paint(hwnd);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!st->mouseTracked) {
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
                if (::TrackMouseEvent(&tme)) st->mouseTracked = true;
            }
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            int prev = st->hoverBtn;
            st->hoverBtn = PtInRectF(st->rcCancel, x, y) ? 1 : (PtInRectF(st->rcConfirm, x, y) ? 2 : 0);
            if (st->hoverBtn != prev) st->StartAnim();
            return 0;
        }
        case WM_MOUSELEAVE:
            st->mouseTracked = false;
            if (st->hoverBtn != 0) {
                st->hoverBtn = 0;
                st->StartAnim();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            if (PtInRectF(st->rcCancel, x, y)) {
                st->accepted = false;
                st->done = true;
            } else if (PtInRectF(st->rcConfirm, x, y)) {
                st->accepted = true;
                st->done = true;
            } else if (y < 46.0f * st->scale) {
                ::ReleaseCapture();
                ::SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { st->accepted = false; st->done = true; return 0; }
            if (wp == VK_RETURN) { st->accepted = true; st->done = true; return 0; }
            break;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                ::SetCursor(::LoadCursorW(nullptr, st->hoverBtn != 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_DESTROY:
            st->animRunning = false;
            st->canvas.Release();
            return 0;
        case WM_CLOSE:
            st->accepted = false;
            st->done = true;
            return 0;
        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// 2. Direct2D HSV Color Picker Dialog
// ============================================================================

struct ColorDlgState {
    D2DEngine* engine = nullptr;
    HwndCanvas canvas;
    Lang lang = Lang::TR;
    float scale = 1.0f;

    float hue = 215.0f;
    float sat = 0.65f;
    float val = 0.90f;
    uint32_t currentArgb = 0xFF5EA8FF;
    uint32_t origArgb = 0xFF5EA8FF;

    ComPtr<ID2D1Bitmap> svBitmap;
    float svBitmapHue = -1.0f;
    ComPtr<ID2D1Bitmap> hueBitmap;

    D2DTextBox hexInput;
    bool caretVisible = true;
    int dragMode = 0; // 1=SV square, 2=Hue bar
    int hoverBtn = 0; // 1=Cancel, 2=OK
    float hoverAnim[2] = {};
    bool animRunning = false;
    bool mouseTracked = false;
    bool done = false;
    bool accepted = false;

    bool IsAnimating() const noexcept { return animRunning || dragMode != 0; }
    void StartAnim() noexcept { animRunning = true; }

    void TickFrame(HWND hwnd, float dtSec) {
        if (!animRunning && dragMode == 0) return;
        float dt = std::clamp(dtSec, 0.0005f, 0.05f);
        bool any = false;
        if (SmoothToward(hoverAnim[0], hoverBtn == 1 ? 1.0f : 0.0f, dt, 20.0f, 0.004f)) any = true;
        if (SmoothToward(hoverAnim[1], hoverBtn == 2 ? 1.0f : 0.0f, dt, 20.0f, 0.004f)) any = true;
        Paint(hwnd);
        ::ValidateRect(hwnd, nullptr);
        if (!any && dragMode == 0) animRunning = false;
    }

    D2D1_RECT_F rcSv = {};
    D2D1_RECT_F rcHue = {};
    D2D1_RECT_F rcPresets[8] = {};
    D2D1_RECT_F rcCancel = {};
    D2D1_RECT_F rcOk = {};

    static constexpr uint32_t kPresets[8] = {
        0xFF0A0D14, 0xFF101726, 0xFF1A2234, 0xFF5EA8FF,
        0xFF8B5CF6, 0xFF22C55E, 0xFFF43F5E, 0xFFF59E0B
    };

    void SyncHexFromHsv() {
        currentArgb = HsvToArgb(hue, sat, val, 255);
        hexInput.text = Utf8ToWide(FormatHexColor(currentArgb, false));
        hexInput.caretPos = hexInput.text.size();
        hexInput.selectAll = false;
    }

    void SyncHsvFromHex() {
        uint32_t parsed = 0;
        if (ParseHexColor(WideToUtf8(hexInput.text), parsed)) {
            currentArgb = parsed | 0xFF000000u;
            HsvColor hsv = ArgbToHsv(currentArgb);
            hue = hsv.h;
            sat = hsv.s;
            val = hsv.v;
        }
    }

    void EnsureBitmaps(ID2D1RenderTarget* rt) {
        if (!rt) return;
        constexpr int kSvDim = 128;
        if (!svBitmap || std::fabs(svBitmapHue - hue) > 0.25f) {
            std::vector<uint8_t> px(static_cast<size_t>(kSvDim) * kSvDim * 4);
            for (int y = 0; y < kSvDim; ++y) {
                float v = 1.0f - static_cast<float>(y) / (kSvDim - 1);
                for (int x = 0; x < kSvDim; ++x) {
                    float s = static_cast<float>(x) / (kSvDim - 1);
                    uint32_t c = HsvToArgb(hue, s, v, 255);
                    size_t i = (static_cast<size_t>(y) * kSvDim + x) * 4;
                    px[i + 0] = static_cast<uint8_t>(c & 0xFF);
                    px[i + 1] = static_cast<uint8_t>((c >> 8) & 0xFF);
                    px[i + 2] = static_cast<uint8_t>((c >> 16) & 0xFF);
                    px[i + 3] = 255;
                }
            }
            D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            svBitmap.Reset();
            rt->CreateBitmap(D2D1::SizeU(kSvDim, kSvDim), px.data(), kSvDim * 4, bp, svBitmap.Put());
            svBitmapHue = hue;
        }

        if (!hueBitmap) {
            constexpr int kHueW = 256;
            std::vector<uint8_t> hpx(static_cast<size_t>(kHueW) * 4);
            for (int x = 0; x < kHueW; ++x) {
                float h = static_cast<float>(x) / (kHueW - 1) * 359.9f;
                uint32_t c = HsvToArgb(h, 1.0f, 1.0f, 255);
                hpx[x * 4 + 0] = static_cast<uint8_t>(c & 0xFF);
                hpx[x * 4 + 1] = static_cast<uint8_t>((c >> 8) & 0xFF);
                hpx[x * 4 + 2] = static_cast<uint8_t>((c >> 16) & 0xFF);
                hpx[x * 4 + 3] = 255;
            }
            D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            rt->CreateBitmap(D2D1::SizeU(kHueW, 1), hpx.data(), kHueW * 4, bp, hueBitmap.Put());
        }
    }

    void Paint(HWND hwnd) {
        RECT cr = {};
        ::GetClientRect(hwnd, &cr);
        int w = std::max(1, static_cast<int>(cr.right - cr.left));
        int h = std::max(1, static_cast<int>(cr.bottom - cr.top));
        if (!canvas.EnsureTarget(*engine, hwnd, w, h)) return;
        auto* rt = canvas.BeginDraw();
        if (!rt) return;

        EnsureBitmaps(rt);

        float fw = static_cast<float>(w);
        float fh = static_cast<float>(h);
        float s = scale;
        float pad = 18.0f * s;

        rt->Clear(ArgbToD2D(palette::kBgElevated));

        // Title
        auto titleFmt = engine->CreateTextFormat(14.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                 DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        auto titleBr = engine->GetSolidBrush(rt, palette::kTextPrimary);
        auto whiteBr = engine->GetSolidBrush(rt, D2D1::ColorF(1, 1, 1, 0.95f));
        auto darkBr = engine->GetSolidBrush(rt, D2D1::ColorF(0, 0, 0, 0.75f));

        std::wstring titleStr = Tr(lang, StrId::ColorPickerTitle);
        if (titleFmt && titleBr) {
            rt->DrawTextW(titleStr.c_str(), static_cast<UINT32>(titleStr.size()), titleFmt.Get(),
                          D2D1::RectF(pad, 12.0f * s, fw - pad, 38.0f * s), titleBr.Get());
        }

        // 2D SV Square
        rcSv = D2D1::RectF(pad, 46.0f * s, fw - pad, 212.0f * s);
        if (svBitmap) {
            ScopedRoundedClip clip(engine->D2DFactory(), rt, D2D1::RoundedRect(rcSv, 8.0f * s, 8.0f * s));
            rt->DrawBitmap(svBitmap.Get(), rcSv, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        DrawGlassCard(rt, *engine, rcSv, 8.0f * s, 0x00000000, palette::kBorderStrong, 1.0f);

        // Reticle on SV square
        float rx = rcSv.left + sat * (rcSv.right - rcSv.left);
        float ry = rcSv.top + (1.0f - val) * (rcSv.bottom - rcSv.top);
        if (darkBr) rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(rx, ry), 7.5f * s, 7.5f * s), darkBr.Get(), 2.4f * s);
        if (whiteBr) rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(rx, ry), 6.2f * s, 6.2f * s), whiteBr.Get(), 1.8f * s);

        // Horizontal Hue bar
        rcHue = D2D1::RectF(pad, rcSv.bottom + 14.0f * s, fw - pad, rcSv.bottom + 30.0f * s);
        if (hueBitmap) {
            ScopedRoundedClip clip(engine->D2DFactory(), rt, D2D1::RoundedRect(rcHue, 8.0f * s, 8.0f * s));
            rt->DrawBitmap(hueBitmap.Get(), rcHue, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        float hx = rcHue.left + (hue / 360.0f) * (rcHue.right - rcHue.left);
        float hy = (rcHue.top + rcHue.bottom) * 0.5f;
        if (darkBr) rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(hx, hy), 9.0f * s, 9.0f * s), darkBr.Get());
        if (whiteBr) rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(hx, hy), 7.0f * s, 7.0f * s), whiteBr.Get());

        // Swatch preview + Hex D2DTextBox
        float rowY = rcHue.bottom + 14.0f * s;
        D2D1_RECT_F swatchRc = D2D1::RectF(pad, rowY, pad + 56.0f * s, rowY + 32.0f * s);
        DrawGlassCard(rt, *engine, swatchRc, 7.0f * s, currentArgb, palette::kBorderStrong, 1.2f);

        hexInput.bounds = D2D1::RectF(swatchRc.right + 10.0f * s, rowY, fw - pad, rowY + 32.0f * s);
        hexInput.Draw(rt, *engine, s, caretVisible);

        // 8 Preset swatches
        float preY = rowY + 42.0f * s;
        float gap = 8.0f * s;
        float preW = ((fw - 2.0f * pad) - gap * 7.0f) / 8.0f;
        for (int i = 0; i < 8; ++i) {
            float px = pad + i * (preW + gap);
            rcPresets[i] = D2D1::RectF(px, preY, px + preW, preY + 24.0f * s);
            bool sel = ((currentArgb & 0x00FFFFFFu) == (kPresets[i] & 0x00FFFFFFu));
            DrawGlassCard(rt, *engine, rcPresets[i], 6.0f * s, kPresets[i],
                          sel ? 0xFFFFFFFF : palette::kBorderSubtle, sel ? 1.8f : 1.0f);
        }

        // Bottom OK / Cancel
        float btnW = 92.0f * s;
        float btnH = 34.0f * s;
        float btnY = fh - pad - btnH;
        rcOk     = D2D1::RectF(fw - pad - btnW, btnY, fw - pad, btnY + btnH);
        rcCancel = D2D1::RectF(rcOk.left - 10.0f * s - btnW, btnY, rcOk.left - 10.0f * s, btnY + btnH);

        DrawPillButton(rt, *engine, rcCancel, Tr(lang, StrId::BtnCancel), s, hoverBtn == 1, false, palette::kAccentBlue, false, 12.0f, hoverAnim[0]);
        DrawPillButton(rt, *engine, rcOk, Tr(lang, StrId::BtnOk), s, hoverBtn == 2, true, palette::kAccentBlue, true, 12.0f, hoverAnim[1]);

        if (!canvas.EndDraw()) {
            svBitmap.Reset();
            hueBitmap.Reset();
        }
    }

    void UpdateFromDrag(float x, float y) {
        if (dragMode == 1) {
            sat = std::clamp((x - rcSv.left) / std::max(1.0f, rcSv.right - rcSv.left), 0.0f, 1.0f);
            val = std::clamp(1.0f - (y - rcSv.top) / std::max(1.0f, rcSv.bottom - rcSv.top), 0.0f, 1.0f);
            SyncHexFromHsv();
        } else if (dragMode == 2) {
            hue = std::clamp((x - rcHue.left) / std::max(1.0f, rcHue.right - rcHue.left), 0.0f, 0.999f) * 360.0f;
            SyncHexFromHsv();
        }
    }
};

LRESULT CALLBACK ColorDlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* st = reinterpret_cast<ColorDlgState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!st) return ::DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_NCCALCSIZE:
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (wp == kCaretTimerId) {
                st->caretVisible = !st->caretVisible;
                if (st->hexInput.focused) ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            ::BeginPaint(hwnd, &ps);
            st->Paint(hwnd);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!st->mouseTracked) {
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
                if (::TrackMouseEvent(&tme)) st->mouseTracked = true;
            }
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            if (st->dragMode != 0) {
                st->UpdateFromDrag(x, y);
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            int prev = st->hoverBtn;
            st->hoverBtn = PtInRectF(st->rcCancel, x, y) ? 1 : (PtInRectF(st->rcOk, x, y) ? 2 : 0);
            if (st->hoverBtn != prev) st->StartAnim();
            return 0;
        }
        case WM_MOUSELEAVE:
            st->mouseTracked = false;
            if (st->hoverBtn != 0) {
                st->hoverBtn = 0;
                st->StartAnim();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            st->hexInput.focused = false;

            if (PtInRectF(st->rcSv, x, y)) {
                st->dragMode = 1;
                ::SetCapture(hwnd);
                st->UpdateFromDrag(x, y);
                ::InvalidateRect(hwnd, nullptr, FALSE);
            } else if (PtInRectF(st->rcHue, x, y)) {
                st->dragMode = 2;
                ::SetCapture(hwnd);
                st->UpdateFromDrag(x, y);
                ::InvalidateRect(hwnd, nullptr, FALSE);
            } else if (st->hexInput.HitTest(x, y)) {
                st->hexInput.focused = true;
                st->hexInput.caretPos = st->hexInput.text.size();
                st->caretVisible = true;
                ::InvalidateRect(hwnd, nullptr, FALSE);
            } else if (PtInRectF(st->rcCancel, x, y)) {
                st->accepted = false;
                st->done = true;
            } else if (PtInRectF(st->rcOk, x, y)) {
                st->SyncHsvFromHex();
                st->accepted = true;
                st->done = true;
            } else {
                bool hitPreset = false;
                for (int i = 0; i < 8; ++i) {
                    if (PtInRectF(st->rcPresets[i], x, y)) {
                        HsvColor hsv = ArgbToHsv(ColorDlgState::kPresets[i]);
                        st->hue = hsv.h;
                        st->sat = hsv.s;
                        st->val = hsv.v;
                        st->SyncHexFromHsv();
                        ::InvalidateRect(hwnd, nullptr, FALSE);
                        hitPreset = true;
                        break;
                    }
                }
                if (!hitPreset && y < 40.0f * st->scale) {
                    ::ReleaseCapture();
                    ::SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                }
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (st->dragMode != 0) {
                st->dragMode = 0;
                ::ReleaseCapture();
            }
            return 0;
        case WM_CAPTURECHANGED:
            st->dragMode = 0;
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt = {};
                ::GetCursorPos(&pt);
                ::ScreenToClient(hwnd, &pt);
                float fx = static_cast<float>(pt.x);
                float fy = static_cast<float>(pt.y);
                LPWSTR cur = IDC_ARROW;
                if (PtInRectF(st->rcSv, fx, fy) || PtInRectF(st->rcHue, fx, fy)) cur = IDC_CROSS;
                else if (st->hexInput.HitTest(fx, fy)) cur = IDC_IBEAM;
                else if (st->hoverBtn != 0) cur = IDC_HAND;
                ::SetCursor(::LoadCursorW(nullptr, cur));
                return TRUE;
            }
            break;
        case WM_DESTROY:
            ::KillTimer(hwnd, kCaretTimerId);
            st->animRunning = false;
            st->svBitmap.Reset();
            st->hueBitmap.Reset();
            st->canvas.Release();
            return 0;
        case WM_CHAR:
            if (st->hexInput.HandleChar(static_cast<wchar_t>(wp))) {
                st->SyncHsvFromHex();
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { st->accepted = false; st->done = true; return 0; }
            if (wp == VK_RETURN) { st->SyncHsvFromHex(); st->accepted = true; st->done = true; return 0; }
            if (st->hexInput.HandleKeyDown(wp, hwnd)) {
                st->SyncHsvFromHex();
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_CLOSE:
            st->accepted = false;
            st->done = true;
            return 0;
        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// 3. Auto-Rule Editor Dialog (Pure D2DTextBox — Zero Win32 EDIT)
// ============================================================================

struct RuleDlgState {
    D2DEngine* engine = nullptr;
    HwndCanvas canvas;
    Lang lang = Lang::TR;
    float scale = 1.0f;

    D2DTextBox nameBox;
    D2DTextBox procBox;
    D2DTextBox titleBox;
    bool ruleEnabled = true;
    float toggleAnim = 1.0f;
    bool useDefaultStyle = true;
    VeilStyle styleOverride = VeilStyle::ObsidianVeil;
    bool validationError = false;
    bool caretVisible = true;
    int hoverId = 0; // 1=Cancel, 2=Save, 3=Toggle, 10..14=Style pills
    float hoverBtnAnim[2] = {};
    float hoverPillAnim[5] = {};
    bool animRunning = false;
    bool mouseTracked = false;
    bool done = false;
    bool accepted = false;

    bool IsAnimating() const noexcept { return animRunning; }
    void StartAnim() noexcept { animRunning = true; }

    void TickFrame(HWND hwnd, float dtSec) {
        if (!animRunning) return;
        float dt = std::clamp(dtSec, 0.0005f, 0.05f);
        bool any = false;
        if (SmoothToward(toggleAnim, ruleEnabled ? 1.0f : 0.0f, dt, 22.0f, 0.004f)) any = true;
        if (SmoothToward(hoverBtnAnim[0], hoverId == 1 ? 1.0f : 0.0f, dt, 20.0f, 0.004f)) any = true;
        if (SmoothToward(hoverBtnAnim[1], hoverId == 2 ? 1.0f : 0.0f, dt, 20.0f, 0.004f)) any = true;
        for (int i = 0; i < 5; ++i) {
            if (SmoothToward(hoverPillAnim[i], hoverId == (10 + i) ? 1.0f : 0.0f, dt, 20.0f, 0.004f)) any = true;
        }
        Paint(hwnd);
        ::ValidateRect(hwnd, nullptr);
        if (!any) animRunning = false;
    }

    D2D1_RECT_F rcToggle = {};
    D2D1_RECT_F rcStylePills[5] = {};
    D2D1_RECT_F rcCancel = {};
    D2D1_RECT_F rcSave = {};

    D2DTextBox* FocusedBox() noexcept {
        if (nameBox.focused) return &nameBox;
        if (procBox.focused) return &procBox;
        if (titleBox.focused) return &titleBox;
        return nullptr;
    }

    void FocusIndex(int idx) noexcept {
        nameBox.focused = (idx == 0);
        procBox.focused = (idx == 1);
        titleBox.focused = (idx == 2);
        if (auto* b = FocusedBox()) {
            b->caretPos = b->text.size();
            b->selectAll = false;
        }
    }

    void Paint(HWND hwnd) {
        RECT cr = {};
        ::GetClientRect(hwnd, &cr);
        int w = std::max(1, static_cast<int>(cr.right - cr.left));
        int h = std::max(1, static_cast<int>(cr.bottom - cr.top));
        if (!canvas.EnsureTarget(*engine, hwnd, w, h)) return;
        auto* rt = canvas.BeginDraw();
        if (!rt) return;

        float fw = static_cast<float>(w);
        float fh = static_cast<float>(h);
        float s = scale;
        float pad = 22.0f * s;

        rt->Clear(ArgbToD2D(palette::kBgElevated));

        auto accentBr = engine->GetSolidBrush(rt, palette::kAccentBlue);
        auto titleBr = engine->GetSolidBrush(rt, palette::kTextPrimary);
        auto lblBr = engine->GetSolidBrush(rt, palette::kTextSecondary);
        if (accentBr) rt->FillRectangle(D2D1::RectF(0, 0, fw, 3.0f * s), accentBr.Get());

        auto titleFmt = engine->CreateTextFormat(15.5f * s, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        auto lblFmt = engine->CreateTextFormat(11.5f * s, DWRITE_FONT_WEIGHT_MEDIUM);

        std::wstring modalTitle = Tr(lang, StrId::RuleModalTitle);
        if (titleFmt && titleBr) {
            rt->DrawTextW(modalTitle.c_str(), static_cast<UINT32>(modalTitle.size()), titleFmt.Get(),
                          D2D1::RectF(pad, 16.0f * s, fw - pad, 42.0f * s), titleBr.Get());
        }

        float y = 52.0f * s;
        auto drawField = [&](StrId labelId, D2DTextBox& box) {
            std::wstring lbl = Tr(lang, labelId);
            if (lblFmt && lblBr) {
                rt->DrawTextW(lbl.c_str(), static_cast<UINT32>(lbl.size()), lblFmt.Get(),
                              D2D1::RectF(pad, y, fw - pad, y + 18.0f * s), lblBr.Get());
            }
            y += 22.0f * s;
            box.bounds = D2D1::RectF(pad, y, fw - pad, y + 34.0f * s);
            box.Draw(rt, *engine, s, caretVisible);
            y += 46.0f * s;
        };

        drawField(StrId::RuleNameLabel, nameBox);
        drawField(StrId::RuleProcessLabel, procBox);
        drawField(StrId::RuleTitleLabel, titleBox);

        // Rule Style override selector (Default / Frosted / Obsidian / Hatch / Minimal)
        std::wstring stLbl = Tr(lang, StrId::RuleStyleLabel);
        if (lblFmt && lblBr) {
            rt->DrawTextW(stLbl.c_str(), static_cast<UINT32>(stLbl.size()), lblFmt.Get(),
                          D2D1::RectF(pad, y, fw - pad, y + 18.0f * s), lblBr.Get());
        }
        y += 22.0f * s;
        const wchar_t* shortStylesTr[5] = {L"Varsayılan", L"Buzlu", L"Obsidyen", L"Izgara", L"Minimal"};
        const wchar_t* shortStylesEn[5] = {L"Default", L"Frosted", L"Obsidian", L"Hatch", L"Minimal"};
        float pillGap = 6.0f * s;
        float pillW = ((fw - 2.0f * pad) - pillGap * 4.0f) / 5.0f;
        for (int i = 0; i < 5; ++i) {
            rcStylePills[i] = D2D1::RectF(pad + i * (pillW + pillGap), y, pad + i * (pillW + pillGap) + pillW, y + 28.0f * s);
            bool active = (i == 0) ? useDefaultStyle : (!useDefaultStyle && static_cast<int>(styleOverride) == (i - 1));
            std::wstring pLbl = (lang == Lang::TR) ? shortStylesTr[i] : shortStylesEn[i];
            DrawPillButton(rt, *engine, rcStylePills[i], pLbl, s, hoverId == (10 + i), active, palette::kAccentBlue, active, 10.2f, hoverPillAnim[i]);
        }
        y += 38.0f * s;

        // Enabled toggle row
        std::wstring enLbl = Tr(lang, StrId::RuleEnabledLabel);
        if (lblFmt && titleBr) {
            rt->DrawTextW(enLbl.c_str(), static_cast<UINT32>(enLbl.size()), lblFmt.Get(),
                          D2D1::RectF(pad, y + 2.0f * s, fw - pad - 60.0f * s, y + 26.0f * s), titleBr.Get());
        }
        rcToggle = D2D1::RectF(fw - pad - 44.0f * s, y + 2.0f * s, fw - pad, y + 24.0f * s);
        DrawToggleSwitch(rt, *engine, rcToggle, ruleEnabled, hoverId == 3, palette::kSuccessGreen, toggleAnim);

        // Validation hint if user tries to save with empty process & title
        if (validationError) {
            auto errBr = engine->GetSolidBrush(rt, palette::kDangerRose);
            std::wstring errMsg = Tr(lang, StrId::RuleValidationError);
            if (lblFmt && errBr) {
                rt->DrawTextW(errMsg.c_str(), static_cast<UINT32>(errMsg.size()), lblFmt.Get(),
                              D2D1::RectF(pad, fh - pad - 58.0f * s, fw - pad, fh - pad - 38.0f * s), errBr.Get());
            }
        }

        // Bottom buttons
        float btnW = 96.0f * s;
        float btnH = 34.0f * s;
        float btnY = fh - pad - btnH;
        rcSave   = D2D1::RectF(fw - pad - btnW, btnY, fw - pad, btnY + btnH);
        rcCancel = D2D1::RectF(rcSave.left - 10.0f * s - btnW, btnY, rcSave.left - 10.0f * s, btnY + btnH);

        DrawPillButton(rt, *engine, rcCancel, Tr(lang, StrId::BtnCancel), s, hoverId == 1, false, palette::kAccentBlue, false, 12.0f, hoverBtnAnim[0]);
        DrawPillButton(rt, *engine, rcSave, Tr(lang, StrId::BtnSave), s, hoverId == 2, true, palette::kAccentBlue, true, 12.0f, hoverBtnAnim[1]);

        canvas.EndDraw();
    }
};

LRESULT CALLBACK RuleDlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* st = reinterpret_cast<RuleDlgState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!st) return ::DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
        case WM_NCCALCSIZE:
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (wp == kCaretTimerId) {
                st->caretVisible = !st->caretVisible;
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            ::BeginPaint(hwnd, &ps);
            st->Paint(hwnd);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!st->mouseTracked) {
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
                if (::TrackMouseEvent(&tme)) st->mouseTracked = true;
            }
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            int prev = st->hoverId;
            if (PtInRectF(st->rcCancel, x, y)) st->hoverId = 1;
            else if (PtInRectF(st->rcSave, x, y)) st->hoverId = 2;
            else if (PtInRectF(st->rcToggle, x, y)) st->hoverId = 3;
            else {
                st->hoverId = 0;
                for (int i = 0; i < 5; ++i) {
                    if (PtInRectF(st->rcStylePills[i], x, y)) { st->hoverId = 10 + i; break; }
                }
            }
            if (st->hoverId != prev) st->StartAnim();
            return 0;
        }
        case WM_MOUSELEAVE:
            st->mouseTracked = false;
            if (st->hoverId != 0) {
                st->hoverId = 0;
                st->StartAnim();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            float x = static_cast<float>(static_cast<short>(LOWORD(lp)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lp)));
            if (st->nameBox.HitTest(x, y)) { st->FocusIndex(0); ::InvalidateRect(hwnd, nullptr, FALSE); }
            else if (st->procBox.HitTest(x, y)) { st->FocusIndex(1); st->validationError = false; ::InvalidateRect(hwnd, nullptr, FALSE); }
            else if (st->titleBox.HitTest(x, y)) { st->FocusIndex(2); st->validationError = false; ::InvalidateRect(hwnd, nullptr, FALSE); }
            else if (PtInRectF(st->rcToggle, x, y)) {
                st->ruleEnabled = !st->ruleEnabled;
                st->StartAnim();
            } else if (PtInRectF(st->rcCancel, x, y)) {
                st->accepted = false;
                st->done = true;
            } else if (PtInRectF(st->rcSave, x, y)) {
                if (TrimAscii(WideToUtf8(st->procBox.text)).empty() &&
                    TrimAscii(WideToUtf8(st->titleBox.text)).empty()) {
                    st->validationError = true;
                    st->FocusIndex(1);
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    st->accepted = true;
                    st->done = true;
                }
            } else {
                bool hitPill = false;
                for (int i = 0; i < 5; ++i) {
                    if (PtInRectF(st->rcStylePills[i], x, y)) {
                        if (i == 0) st->useDefaultStyle = true;
                        else {
                            st->useDefaultStyle = false;
                            st->styleOverride = static_cast<VeilStyle>(i - 1);
                        }
                        ::InvalidateRect(hwnd, nullptr, FALSE);
                        hitPill = true;
                        break;
                    }
                }
                if (!hitPill && y < 44.0f * st->scale) {
                    ::ReleaseCapture();
                    ::SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                }
            }
            return 0;
        }
        case WM_CHAR:
            if (auto* b = st->FocusedBox()) {
                if (b->HandleChar(static_cast<wchar_t>(wp))) {
                    st->validationError = false;
                    st->caretVisible = true;
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { st->accepted = false; st->done = true; return 0; }
            if (wp == VK_RETURN) {
                if (TrimAscii(WideToUtf8(st->procBox.text)).empty() &&
                    TrimAscii(WideToUtf8(st->titleBox.text)).empty()) {
                    st->validationError = true;
                    st->FocusIndex(1);
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    st->accepted = true;
                    st->done = true;
                }
                return 0;
            }
            if (wp == VK_TAB) {
                int cur = st->nameBox.focused ? 0 : (st->procBox.focused ? 1 : 2);
                st->FocusIndex((cur + 1) % 3);
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (auto* b = st->FocusedBox()) {
                if (b->HandleKeyDown(wp, hwnd)) {
                    st->validationError = false;
                    st->caretVisible = true;
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            break;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt = {};
                ::GetCursorPos(&pt);
                ::ScreenToClient(hwnd, &pt);
                float fx = static_cast<float>(pt.x);
                float fy = static_cast<float>(pt.y);
                LPWSTR cur = IDC_ARROW;
                if (st->nameBox.HitTest(fx, fy) || st->procBox.HitTest(fx, fy) || st->titleBox.HitTest(fx, fy)) {
                    cur = IDC_IBEAM;
                } else if (st->hoverId != 0) {
                    cur = IDC_HAND;
                }
                ::SetCursor(::LoadCursorW(nullptr, cur));
                return TRUE;
            }
            break;
        case WM_DESTROY:
            ::KillTimer(hwnd, kCaretTimerId);
            st->animRunning = false;
            st->canvas.Release();
            return 0;
        case WM_CLOSE:
            st->accepted = false;
            st->done = true;
            return 0;
        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

void RegisterDialogClassOnce(HINSTANCE hInst, const wchar_t* name, WNDPROC proc) {
    WNDCLASSEXW wc = {};
    if (::GetClassInfoExW(hInst, name, &wc)) return;
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = proc;
    wc.hInstance = hInst;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = name;
    ::RegisterClassExW(&wc);
}

} // namespace

bool ShowThemedConfirmDialog(
    HWND parent,
    HINSTANCE hInst,
    D2DEngine& engine,
    Lang lang,
    int uiScalePercent,
    bool excludeFromCapture,
    const std::wstring& title,
    const std::wstring& message,
    bool dangerConfirm) {
    RegisterDialogClassOnce(hInst, kClsConfirmDlg, ConfirmDlgProc);

    UINT dpi = GetDpiForWindowSafe(parent);
    float scale = EffectiveScale(dpi, uiScalePercent);
    int w = static_cast<int>(std::lround(410.0f * scale));
    int h = static_cast<int>(std::lround(196.0f * scale));
    RECT rc = CenterRectOverParent(parent, w, h);

    ConfirmDlgState state;
    state.engine = &engine;
    state.lang = lang;
    state.scale = scale;
    state.title = title;
    state.body = message;
    state.danger = dangerConfirm;

    HWND dlg = ::CreateWindowExW(
        WS_EX_DLGMODALFRAME | WS_EX_TOOLWINDOW,
        kClsConfirmDlg, title.c_str(),
        WS_POPUP | WS_BORDER,
        rc.left, rc.top, w, h,
        parent, nullptr, hInst, &state);
    if (!dlg) return false;

    ApplyDwmFramelessStyle(dlg, true, RGB(58, 78, 114));
    SetWindowCaptureExclusion(dlg, excludeFromCapture);
    RunModalLoop(parent, dlg, state);
    return state.accepted;
}

bool ShowHsvColorPickerDialog(
    HWND parent,
    HINSTANCE hInst,
    D2DEngine& engine,
    Lang lang,
    int uiScalePercent,
    bool excludeFromCapture,
    uint32_t& inOutArgb) {
    RegisterDialogClassOnce(hInst, kClsColorDlg, ColorDlgProc);

    UINT dpi = GetDpiForWindowSafe(parent);
    float scale = EffectiveScale(dpi, uiScalePercent);
    int w = static_cast<int>(std::lround(360.0f * scale));
    int h = static_cast<int>(std::lround(388.0f * scale));
    RECT rc = CenterRectOverParent(parent, w, h);

    ColorDlgState state;
    state.engine = &engine;
    state.lang = lang;
    state.scale = scale;
    state.origArgb = inOutArgb | 0xFF000000u;
    HsvColor hsv = ArgbToHsv(state.origArgb);
    state.hue = hsv.h;
    state.sat = hsv.s;
    state.val = hsv.v;
    state.hexInput.placeholder = L"#5EA8FF";
    state.hexInput.maxLength = 9;
    state.SyncHexFromHsv();

    HWND dlg = ::CreateWindowExW(
        WS_EX_DLGMODALFRAME | WS_EX_TOOLWINDOW,
        kClsColorDlg, Tr(lang, StrId::ColorPickerTitle),
        WS_POPUP | WS_BORDER,
        rc.left, rc.top, w, h,
        parent, nullptr, hInst, &state);
    if (!dlg) return false;

    ApplyDwmFramelessStyle(dlg, true, RGB(64, 96, 148));
    SetWindowCaptureExclusion(dlg, excludeFromCapture);
    ::SetTimer(dlg, kCaretTimerId, 530, nullptr);
    RunModalLoop(parent, dlg, state);

    if (state.accepted) {
        inOutArgb = state.currentArgb | 0xFF000000u;
        return true;
    }
    return false;
}

bool ShowRuleEditorDialog(
    HWND parent,
    HINSTANCE hInst,
    D2DEngine& engine,
    Lang lang,
    int uiScalePercent,
    bool excludeFromCapture,
    AutoRule& inOutRule) {
    RegisterDialogClassOnce(hInst, kClsRuleDlg, RuleDlgProc);

    UINT dpi = GetDpiForWindowSafe(parent);
    float scale = EffectiveScale(dpi, uiScalePercent);
    int w = static_cast<int>(std::lround(468.0f * scale));
    int h = static_cast<int>(std::lround(458.0f * scale));
    RECT rc = CenterRectOverParent(parent, w, h);

    RuleDlgState state;
    state.engine = &engine;
    state.lang = lang;
    state.scale = scale;
    state.nameBox.text = Utf8ToWide(inOutRule.name);
    state.nameBox.placeholder = (lang == Lang::TR) ? L"Örn: Gizli Mesajlar" : L"e.g. Private Messages";
    state.procBox.text = Utf8ToWide(inOutRule.processPattern);
    state.procBox.placeholder = L"Discord.exe / *keepass*";
    state.titleBox.text = Utf8ToWide(inOutRule.titlePattern);
    state.titleBox.placeholder = L"*.env* / *Secret*";
    state.ruleEnabled = inOutRule.enabled;
    state.toggleAnim = inOutRule.enabled ? 1.0f : 0.0f;
    state.useDefaultStyle = inOutRule.useDefaultStyle;
    state.styleOverride = inOutRule.styleOverride;
    state.FocusIndex(0);

    HWND dlg = ::CreateWindowExW(
        WS_EX_DLGMODALFRAME | WS_EX_TOOLWINDOW,
        kClsRuleDlg, Tr(lang, StrId::RuleModalTitle),
        WS_POPUP | WS_BORDER,
        rc.left, rc.top, w, h,
        parent, nullptr, hInst, &state);
    if (!dlg) return false;

    ApplyDwmFramelessStyle(dlg, true, RGB(64, 96, 148));
    SetWindowCaptureExclusion(dlg, excludeFromCapture);
    ::SetTimer(dlg, kCaretTimerId, 530, nullptr);
    RunModalLoop(parent, dlg, state);

    if (state.accepted) {
        std::string name = TrimAscii(WideToUtf8(state.nameBox.text));
        std::string proc = TrimAscii(WideToUtf8(state.procBox.text));
        std::string title = TrimAscii(WideToUtf8(state.titleBox.text));
        if (proc.empty() && title.empty()) return false;
        inOutRule.name = name.empty() ? (!proc.empty() ? proc : title) : name;
        inOutRule.processPattern = proc;
        inOutRule.titlePattern = title;
        inOutRule.enabled = state.ruleEnabled;
        inOutRule.useDefaultStyle = state.useDefaultStyle;
        inOutRule.styleOverride = state.styleOverride;
        return true;
    }
    return false;
}

} // namespace veil
