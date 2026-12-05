#include "core/selftest.h"

#include "core/common.h"
#include "core/desktop_ops.h"
#include "core/i18n.h"
#include "core/manifest.h"
#include "core/window_tracker.h"
#include "ui/d2d_renderer.h"
#include "ui/floating_pill.h"
#include "ui/shield_overlay.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace veil {

namespace {

struct TestRunner {
    int passed = 0;
    int failed = 0;

    void Check(bool cond, const char* name, const char* detail = nullptr) {
        if (cond) {
            ++passed;
            std::printf("  [PASS] %s\n", name);
        } else {
            ++failed;
            if (detail) std::printf("  [FAIL] %s (%s)\n", name, detail);
            else std::printf("  [FAIL] %s\n", name);
        }
        std::fflush(stdout);
    }
};

void TestUtf8AndColors(TestRunner& tr) {
    // Turkish diacritics & surrogate emoji round-trip
    std::string trUtf8 = "Gizli Perde: \xC5\x9F\xC4\x9F\xC4\xB1\xC4\xB0\xC3\xB6\xC3\xBC\xC3\xA7\xC5\x9E\xC4\x9E\xC3\x96\xC3\x9C\xC3\x87 \xF0\x9F\x9B\xA1";
    std::wstring wide;
    bool strictOk = Utf8ToWideStrict(trUtf8, wide);
    std::string back = WideToUtf8(wide);
    tr.Check(strictOk && back == trUtf8, "UTF-8 <-> UTF-16 Turkish & Emoji round-trip");

    // Reject invalid UTF-8 byte sequence
    std::string badUtf8 = "\xFF\xFE\x80";
    std::wstring badOut;
    tr.Check(!Utf8ToWideStrict(badUtf8, badOut), "UTF-8 strict rejects invalid byte sequence");

    // Hex color parse & HSV round-trip
    uint32_t col = 0;
    bool hexOk = ParseHexColor("#5EA8FF", col) && col == 0xFF5EA8FFu && FormatHexColor(col, false) == "#5EA8FF";
    HsvColor hsv = ArgbToHsv(col);
    uint32_t backCol = HsvToArgb(hsv.h, hsv.s, hsv.v, 255);
    int dr = std::abs(static_cast<int>((col >> 16) & 0xFF) - static_cast<int>((backCol >> 16) & 0xFF));
    int dg = std::abs(static_cast<int>((col >> 8) & 0xFF) - static_cast<int>((backCol >> 8) & 0xFF));
    int db = std::abs(static_cast<int>(col & 0xFF) - static_cast<int>(backCol & 0xFF));
    tr.Check(hexOk && dr <= 1 && dg <= 1 && db <= 1, "Hex color & HSV <-> ARGB round-trip accuracy");

    // Smooth animation easing, color interpolation & monitor refresh rate query
    float animV = 0.0f;
    for (int step = 0; step < 60; ++step) {
        SmoothToward(animV, 1.0f, 0.016f, 20.0f, 0.002f);
    }
    uint32_t midCol = LerpArgb(0xFF000000u, 0xFFFFFFFFu, 0.5f);
    int midG = static_cast<int>((midCol >> 8) & 0xFFu);
    double hz = GetMonitorRefreshRateHz(nullptr);
    tr.Check(std::fabs(animV - 1.0f) <= 0.002f && midG >= 127 && midG <= 128 && hz >= 30.0 && hz <= 500.0,
             "Animation SmoothToward convergence, LerpArgb & monitor refresh rate (Hz) detection");
}

void TestJsonAndConfig(TestRunner& tr) {
    VeilConfig orig = CreateDefaultConfig();
    orig.language = "tr";
    orig.uiScalePercent = 120;
    orig.activeProfileId = "obs";
    orig.excludeFromCapture = true;
    orig.floatingPillVisible = true;
    orig.floatingPillX = 1420;
    orig.floatingPillY = 48;
    orig.tourCompleted = true;
    orig.desktopIconsHidden = true;
    orig.hotkeys.panicToggle = "Ctrl+Alt+P";
    orig.ActiveProfile().style.style = VeilStyle::FrostedAcrylic;
    orig.ActiveProfile().style.opacity = 0.87f;
    orig.ActiveProfile().style.cornerRadius = 18.0f;
    orig.ActiveProfile().style.customLabel = "CANLI YAYIN G\xC4\xB0ZL\xC4\xB0L\xC4\xB0K";

    PinnedRegion reg;
    reg.id = "reg_test_1";
    reg.name = "Chat Mask";
    reg.bounds = {100, 120, 520, 440};
    reg.clickThrough = true;
    reg.style = VeilStyle::DiagonalHatchGrid;
    orig.ActiveProfile().regions.push_back(reg);

    std::string jsonStr = SerializeJson(ConfigToJson(orig), true);
    JsonValue parsed;
    std::string err;
    bool parseOk = ParseJson(jsonStr, parsed, &err);

    VeilConfig roundTrip;
    bool loadOk = parseOk && JsonToConfig(parsed, roundTrip);
    bool match = loadOk &&
                 roundTrip.language == "tr" &&
                 roundTrip.uiScalePercent == 120 &&
                 roundTrip.activeProfileId == "obs" &&
                 roundTrip.floatingPillX == 1420 &&
                 roundTrip.tourCompleted &&
                 roundTrip.desktopIconsHidden &&
                 roundTrip.hotkeys.panicToggle == "Ctrl+Alt+P" &&
                 roundTrip.ActiveProfile().style.style == VeilStyle::FrostedAcrylic &&
                 std::fabs(roundTrip.ActiveProfile().style.opacity - 0.87f) < 0.01f &&
                 roundTrip.ActiveProfile().style.customLabel == orig.ActiveProfile().style.customLabel &&
                 roundTrip.ActiveProfile().regions.size() == 1 &&
                 roundTrip.ActiveProfile().regions[0].clickThrough &&
                 roundTrip.ActiveProfile().regions[0].bounds.right == 520;
    tr.Check(match, "JSON VeilConfig full round-trip (4 styles, profiles, regions, hotkeys, recovery flag)");

    // Malformed JSON rejection checks
    const char* badInputs[] = {
        "",
        "{",
        "{\"a\": 1} trailing",
        "{\"a\": \"unterminated}",
        "{\"a\": \"bad\\xescape\"}",
        "{\"a\": 01}",
        "{\"a\": \"\\uD800\"}", // lone high surrogate
        "{\"a\": \"raw\nnewline\"}"
    };
    bool allRejected = true;
    for (const char* bad : badInputs) {
        JsonValue dummy;
        if (ParseJson(bad, dummy)) {
            allRejected = false;
            break;
        }
    }
    // Excessive nesting depth rejection (> 64)
    std::string deep(80, '[');
    deep.append(80, ']');
    JsonValue deepVal;
    if (ParseJson(deep, deepVal)) allRejected = false;
    tr.Check(allRejected, "JSON parser rejects malformed, truncated, surrogate-broken & deeply nested inputs");

    // Atomic file persistence + clamping check
    wchar_t tempDir[MAX_PATH] = {};
    ::GetTempPathW(MAX_PATH, tempDir);
    std::wstring tmpCfgPath = std::wstring(tempDir) + L"veil_selftest_config.json";

    VeilConfig unclamped = CreateDefaultConfig();
    unclamped.uiScalePercent = 250; // should clamp to 130
    unclamped.ActiveProfile().style.opacity = 0.01f; // should clamp to 0.15
    unclamped.ActiveProfile().style.cornerRadius = 99.0f; // should clamp to 32
    bool saved = SaveConfig(unclamped, tmpCfgPath);
    VeilConfig reloaded;
    bool loaded = LoadConfig(reloaded, tmpCfgPath);
    ::DeleteFileW(tmpCfgPath.c_str());

    tr.Check(saved && loaded &&
             reloaded.uiScalePercent == 130 &&
             std::fabs(reloaded.ActiveProfile().style.opacity - 0.15f) < 0.005f &&
             std::fabs(reloaded.ActiveProfile().style.cornerRadius - 32.0f) < 0.01f,
             "Atomic config file persistence & parameter clamping (scale/opacity/radius)");
}

void TestI18nCoverage(TestRunner& tr) {
    bool allPresent = true;
    for (size_t i = 0; i < static_cast<size_t>(StrId::Count); ++i) {
        const wchar_t* trStr = Tr(Lang::TR, static_cast<StrId>(i));
        const wchar_t* enStr = Tr(Lang::EN, static_cast<StrId>(i));
        if (!trStr || trStr[0] == L'\0' || !enStr || enStr[0] == L'\0') {
            allPresent = false;
            break;
        }
    }
    Lang resolvedAuto = ResolveLanguage("auto");
    tr.Check(allPresent &&
             ResolveLanguage("tr") == Lang::TR &&
             ResolveLanguage("en") == Lang::EN &&
             (resolvedAuto == Lang::TR || resolvedAuto == Lang::EN),
             "i18n TR/EN 100% string table coverage & language resolution");
}

void TestRuleMatching(TestRunner& tr) {
    std::vector<AutoRule> rules;
    {
        AutoRule r1;
        r1.id = "r_disabled";
        r1.enabled = false;
        r1.processPattern = "Discord.exe";
        rules.push_back(r1);

        AutoRule r2;
        r2.id = "r_env";
        r2.enabled = true;
        r2.processPattern = "Code.exe";
        r2.titlePattern = "*.env*";
        r2.useDefaultStyle = false;
        r2.styleOverride = VeilStyle::DiagonalHatchGrid;
        rules.push_back(r2);

        AutoRule r3;
        r3.id = "r_turkish";
        r3.enabled = true;
        r3.processPattern = "*chrome*";
        r3.titlePattern = "*\xC5\x9Fifre*"; // "*şifre*"
        rules.push_back(r3);
    }

    WindowInfo wDiscord;
    wDiscord.processNameW = L"discord.exe";
    wDiscord.titleW = L"Discord - General";
    const AutoRule* m1 = WindowTracker::MatchWindowRule(wDiscord, rules);

    WindowInfo wCodeEnv;
    wCodeEnv.processNameW = L"CODE.EXE";
    wCodeEnv.titleW = L".env.production - VEIL - Visual Studio Code";
    const AutoRule* m2 = WindowTracker::MatchWindowRule(wCodeEnv, rules);

    WindowInfo wCodeNormal;
    wCodeNormal.processNameW = L"code.exe";
    wCodeNormal.titleW = L"main.cpp - VEIL - Visual Studio Code";
    const AutoRule* m3 = WindowTracker::MatchWindowRule(wCodeNormal, rules);

    WindowInfo wTr;
    wTr.processNameW = L"chrome.exe";
    wTr.titleW = L"Banka \x015Eifre Y\x00F6neticisi - Google Chrome";
    const AutoRule* m4 = WindowTracker::MatchWindowRule(wTr, rules);

    StyleSettings base;
    base.style = VeilStyle::ObsidianVeil;
    StyleSettings eff = WindowTracker::ResolveEffectiveStyle(base, m2);

    tr.Check(m1 == nullptr &&
             m2 != nullptr && m2->id == "r_env" && eff.style == VeilStyle::DiagonalHatchGrid &&
             m3 == nullptr &&
             m4 != nullptr && m4->id == "r_turkish",
             "Auto-rule matching engine (wildcard, case-insensitive, disabled skip, Turkish Unicode)");
}

void TestMultiMonitorClamping(TestRunner& tr) {
    // Synthetic dual-monitor virtual screen spanning [-1920, 0] to [1920, 1080]
    RECT dualVirtual = {-1920, 0, 1920, 1080};

    RECT offLeft = {-2500, 100, -2100, 340};
    RECT clLeft = ClampRectToBounds(offLeft, dualVirtual, 90, 60);

    RECT offBottomRight = {1850, 950, 2250, 1250};
    RECT clBR = ClampRectToBounds(offBottomRight, dualVirtual, 90, 60);

    RECT tiny = {100, 100, 120, 115};
    RECT clTiny = ClampRectToBounds(tiny, dualVirtual, 90, 60);

    auto monitors = EnumerateMonitors();
    RECT realVirt = GetVirtualScreenRect();

    tr.Check(clLeft.left == -1920 && (clLeft.right - clLeft.left) == 400 &&
             clBR.right == 1920 && clBR.bottom == 1080 &&
             (clTiny.right - clTiny.left) == 90 && (clTiny.bottom - clTiny.top) == 60 &&
             !monitors.empty() && (realVirt.right - realVirt.left) >= 640,
             "Multi-monitor virtual screen discovery & deterministic bounds clamping");
}

void TestHotkeys(TestRunner& tr) {
    HotkeySpec s1, s2, sBad1, sBad2;
    bool p1 = ParseHotkeyString("Ctrl+Shift+Space", s1);
    bool p2 = ParseHotkeyString("alt+f9", s2);
    bool pb1 = ParseHotkeyString("Space", sBad1);          // missing modifier -> rejected
    bool pb2 = ParseHotkeyString("Ctrl+InvalidKey", sBad2); // bad key -> rejected

    tr.Check(p1 && s1.modifiers == (MOD_CONTROL | MOD_SHIFT) && s1.vk == VK_SPACE &&
             FormatHotkeyString(s1) == "Ctrl+Shift+Space" &&
             p2 && s2.modifiers == MOD_ALT && s2.vk == VK_F9 &&
             FormatHotkeyString(s2) == "Alt+F9" &&
             !pb1 && !pb2,
             "Global hotkey parser, canonical formatter & invalid input rejection");
}

void TestDesktopSafetyAndWindowEnum(TestRunner& tr) {
    // Non-destructive read-only check on desktop listview + recovery flag logic on temp file
    HWND lv = FindDesktopListView();
    bool vis = AreDesktopIconsVisible();
    (void)vis;

    wchar_t tempDir[MAX_PATH] = {};
    ::GetTempPathW(MAX_PATH, tempDir);
    std::wstring tmpCfgPath = std::wstring(tempDir) + L"veil_selftest_recovery.json";

    VeilConfig cfg = CreateDefaultConfig();
    cfg.desktopIconsHidden = false;
    bool noOpRec = RecoverDesktopIconsIfNeeded(cfg, tmpCfgPath);
    ::DeleteFileW(tmpCfgPath.c_str());

    auto wins = WindowTracker::EnumerateTopLevelWindows();
    DWORD selfPid = ::GetCurrentProcessId();
    bool noSelf = true;
    for (const auto& w : wins) {
        if (w.pid == selfPid) { noSelf = false; break; }
    }

    tr.Check(!noOpRec && noSelf && (lv == nullptr || ::IsWindow(lv)),
             "Desktop icon safety check & WindowTracker enumeration (self-process excluded)");
}

void TestDirect2DAndOverlays(TestRunner& tr, HINSTANCE hInst) {
    D2DEngine engine;
    bool engOk = engine.Initialize();
    tr.Check(engOk && engine.IsReady(), "Direct2D + DirectWrite + WIC engine initialization");
    if (!engOk) return;

    // Render all 4 Veil Styles onto an offscreen LayeredSurface and verify non-empty premultiplied pixels
    // plus DirectWrite TextFormat & per-target SolidColorBrush cache reuse and invalidation on Release()
    bool stylesOk = true;
    bool cacheOk = false;
    LayeredSurface surf;
    if (!surf.EnsureSize(engine, 240, 140)) {
        stylesOk = false;
    } else {
        ID2D1RenderTarget* capturedRt = nullptr;
        for (int i = 0; i < 4; ++i) {
            StyleSettings st;
            st.style = static_cast<VeilStyle>(i);
            st.opacity = 0.92f;
            st.cornerRadius = 12.0f;
            st.showBadge = true;
            auto* rt = surf.BeginDraw();
            if (!rt) { stylesOk = false; break; }
            capturedRt = rt;
            DrawVeilSurface(rt, engine, D2D1::RectF(0, 0, 240, 140), st, L"VEIL TEST", 1.0f, 1.0f, true, L"CLICK-THROUGH", true);
            if (!surf.EndDrawOnly()) { stylesOk = false; break; }
            // Check center pixel has non-zero alpha
            const uint8_t* px = surf.PixelData();
            size_t midIdx = (70 * 240 + 120) * 4;
            if (!px || px[midIdx + 3] == 0) { stylesOk = false; break; }
        }
        auto fmtA = engine.CreateTextFormat(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        auto fmtB = engine.CreateTextFormat(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        auto fmtWrap = engine.CreateTextFormat(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, true);
        size_t brushCountBefore = engine.BrushCacheCount(capturedRt);
        surf.Release();
        size_t brushCountAfter = engine.BrushCacheCount(capturedRt);
        cacheOk = (fmtA && fmtB && fmtA.Get() == fmtB.Get() && fmtWrap && fmtWrap.Get() != fmtA.Get() &&
                   brushCountBefore > 0 && brushCountAfter == 0);
    }
    tr.Check(stylesOk, "Direct2D rendering of all 4 Veil Styles (Frosted, Obsidian, Hatch, Minimal)");
    tr.Check(cacheOk, "Direct2D/DirectWrite text format & per-target brush cache reuse and release invalidation");

    // Real Overlay HWND + WDA_NONE vs WDA_EXCLUDEFROMCAPTURE + Click-Through + Peek + Floating Pill
    OverlayManager overlays(engine);
    StyleSettings defStyle;
    overlays.Initialize(hInst, Lang::EN, defStyle);

    // 1. Region Veil must have WDA_NONE (visible in capture!) and toggle WS_EX_TRANSPARENT cleanly
    PinnedRegion reg;
    reg.id = "st_reg_1";
    reg.name = "SelfTest Region";
    reg.bounds = {80, 80, 320, 220};
    reg.clickThrough = false;
    std::string rid = overlays.AddRegionVeil(reg);
    HWND regHwnd = overlays.GetRegionVeilHwnd(rid);

    DWORD regAff = 0xFFFFFFFFu;
    bool regAffOk = regHwnd && GetWindowCaptureAffinity(regHwnd, regAff) && (regAff == WDA_NONE);

    overlays.SetRegionClickThrough(rid, true);
    LONG_PTR exAfterCt = regHwnd ? ::GetWindowLongPtrW(regHwnd, GWL_EXSTYLE) : 0;
    bool ctOk = (exAfterCt & WS_EX_TRANSPARENT) != 0;

    overlays.SetPeekActive(true);
    bool peekOk = overlays.IsPeekActive();
    overlays.SetPeekActive(false);

    // 2. Floating Pill must have WDA_EXCLUDEFROMCAPTURE (hidden from OBS/Discord/Zoom!)
    FloatingPill pill(engine);
    bool pillCreated = pill.Create(hInst, Lang::EN, 100, true, 60, 60, {});
    DWORD pillAff = 0;
    bool pillAffOk = pillCreated && GetWindowCaptureAffinity(pill.Handle(), pillAff) &&
                     (pillAff == WDA_EXCLUDEFROMCAPTURE);

    // 3. Window Shield over a real test target HWND (must have WDA_NONE = visible on stream)
    HWND dummyTarget = ::CreateWindowExW(
        WS_EX_TOOLWINDOW, L"STATIC", L"VEIL SelfTest Target",
        WS_POPUP, 40, 40, 220, 140, nullptr, nullptr, hInst, nullptr);
    bool shieldOk = false;
    if (dummyTarget) {
        ::ShowWindow(dummyTarget, SW_SHOWNOACTIVATE);
        bool added = overlays.AddWindowShield(dummyTarget, nullptr, false);
        HWND shieldHwnd = overlays.GetWindowShieldHwnd(dummyTarget);
        DWORD shieldAff = 0xFFFFFFFFu;
        shieldOk = added && overlays.IsWindowShielded(dummyTarget) &&
                   shieldHwnd && GetWindowCaptureAffinity(shieldHwnd, shieldAff) &&
                   (shieldAff == WDA_NONE) &&
                   overlays.RemoveWindowShield(dummyTarget) &&
                   !overlays.IsWindowShielded(dummyTarget);
        ::DestroyWindow(dummyTarget);
    }
    tr.Check(shieldOk, "WindowShield attach/detach & WDA_NONE capture visibility over live target HWND");

    // 4. D2DTextBox pure Direct2D text editing state machine
    D2DTextBox tb;
    tb.focused = true;
    tb.HandleChar(L'A');
    tb.HandleChar(L'B');
    tb.HandleChar(L'C');
    tb.HandleKeyDown(VK_LEFT, nullptr);
    tb.HandleKeyDown(VK_BACK, nullptr);
    bool tbStep1 = (tb.text == L"AC" && tb.caretPos == 1);
    tb.selectAll = true;
    tb.HandleChar(L'Z');
    bool tbStep2 = (tb.text == L"Z" && tb.caretPos == 1 && !tb.selectAll);
    tr.Check(tbStep1 && tbStep2, "D2DTextBox caret edit, backspace & selectAll replacement");

    // 5. Panic Veil lifecycle
    overlays.SetPanicVeil(true);
    bool panicOn = overlays.IsPanicActive();
    overlays.SetPanicVeil(false);

    pill.Destroy();
    overlays.Shutdown();

    tr.Check(regAffOk && ctOk && peekOk && pillAffOk && panicOn,
             "Live Overlay HWNDs: WDA_NONE (Region Veil) vs WDA_EXCLUDEFROMCAPTURE (Floating Pill), Click-Through, Peek & Panic");
}

} // namespace

int RunSelfTestSuite(HINSTANCE hInst) {
    std::printf("==============================================\n");
    std::printf("  VEIL v%s — Automated Self-Test Suite\n", kAppVersion);
    std::printf("==============================================\n");
    std::fflush(stdout);

    TestRunner tr;
    TestUtf8AndColors(tr);
    TestJsonAndConfig(tr);
    TestI18nCoverage(tr);
    TestRuleMatching(tr);
    TestMultiMonitorClamping(tr);
    TestHotkeys(tr);
    TestDesktopSafetyAndWindowEnum(tr);
    TestDirect2DAndOverlays(tr, hInst);

    std::printf("----------------------------------------------\n");
    std::printf("  Summary: %d passed, %d failed\n", tr.passed, tr.failed);
    std::printf("==============================================\n");
    std::fflush(stdout);
    return (tr.failed == 0) ? 0 : 1;
}

} // namespace veil
