#include "core/common.h"
#include "core/desktop_ops.h"
#include "core/i18n.h"
#include "core/manifest.h"
#include "core/selftest.h"
#include "core/window_tracker.h"
#include "ui/d2d_renderer.h"
#include "ui/floating_pill.h"
#include "ui/main_window.h"
#include "ui/shield_overlay.h"
#include "ui/tray_icon.h"

#include <shellapi.h>

#include <cstdio>
#include <string>

namespace {

struct CliOptions {
    bool selftest = false;
    bool smokeTest = false;
    bool minimized = false;
    std::string profile;
    std::wstring renderPreviewPath;
};

CliOptions ParseCliArgs() {
    CliOptions opts;
    int argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (!argv) return opts;

    for (int i = 1; i < argc; ++i) {
        std::wstring arg(argv[i]);
        if (arg == L"--selftest") {
            opts.selftest = true;
        } else if (arg == L"--smoke-test") {
            opts.smokeTest = true;
        } else if (arg == L"--minimized") {
            opts.minimized = true;
        } else if (arg.rfind(L"--profile=", 0) == 0) {
            opts.profile = veil::WideToUtf8(arg.substr(10));
        } else if (arg.rfind(L"--render-preview=", 0) == 0) {
            opts.renderPreviewPath = arg.substr(17);
        }
    }
    ::LocalFree(argv);
    return opts;
}

void AttachConsoleForCliOutput() {
    HANDLE hOut = ::GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD type = (hOut && hOut != INVALID_HANDLE_VALUE) ? ::GetFileType(hOut) : FILE_TYPE_UNKNOWN;
    if (type == FILE_TYPE_UNKNOWN) {
        if (::AttachConsole(ATTACH_PARENT_PROCESS)) {
#if defined(_MSC_VER)
            FILE* outStream = nullptr;
            if (freopen_s(&outStream, "CONOUT$", "w", stdout) != 0) {}
            FILE* errStream = nullptr;
            if (freopen_s(&errStream, "CONOUT$", "w", stderr) != 0) {}
#else
            if (std::freopen("CONOUT$", "w", stdout) == nullptr) {}
            if (std::freopen("CONOUT$", "w", stderr) == nullptr) {}
#endif
        }
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    // 1. Per-Monitor V2 DPI awareness before creating any window
    veil::EnablePerMonitorDpiV2();

    // 2. Initialize COM on STA for Direct2D / DirectWrite / WIC / Shell
    HRESULT comHr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    auto comGuard = veil::MakeScopeExit([comHr]() {
        if (SUCCEEDED(comHr)) ::CoUninitialize();
    });

    CliOptions cli = ParseCliArgs();

    // 3. Automated Self-Test Suite (--selftest)
    if (cli.selftest) {
        AttachConsoleForCliOutput();
        return veil::RunSelfTestSuite(hInstance);
    }

    // 4. Offscreen Direct2D Preview Capture (--render-preview=<path>)
    if (!cli.renderPreviewPath.empty()) {
        AttachConsoleForCliOutput();
        veil::D2DEngine engine;
        if (!engine.Initialize()) return 1;
        veil::VeilConfig cfg = veil::CreateDefaultConfig();
        cfg.tourCompleted = true;
        cfg.language = "en";
        for (auto& p : cfg.profiles) {
            if (p.id == "coding") p.name = "Coding";
            else if (p.id == "meeting") p.name = "Meeting";
            else if (p.id == "obs") p.name = "OBS / Stream";
            p.style.customLabel.clear();
        }
        cfg.ActiveProfile().style.opacity = 0.88f;
        veil::OverlayManager overlays(engine);
        veil::WindowTracker tracker;
        veil::HotkeyManager hotkeys;
        veil::FloatingPill pill(engine);
        veil::TrayIcon tray;
        veil::MainWindow mw(engine, cfg, overlays, tracker, hotkeys, pill, tray);
        bool ok = mw.RenderPreviewToPng(cli.renderPreviewPath, 1440, 900);
        std::printf("[VEIL] RenderPreview -> %s\n", ok ? "OK" : "FAILED");
        std::fflush(stdout);
        return ok ? 0 : 1;
    }

    // 5. Automated Live GUI Smoke Test (--smoke-test)
    if (cli.smokeTest) {
        AttachConsoleForCliOutput();
        veil::D2DEngine engine;
        if (!engine.Initialize()) {
            std::printf("[VEIL SMOKE] FAIL: D2DEngine init\n");
            return 1;
        }
        veil::VeilConfig cfg = veil::CreateDefaultConfig();
        cfg.tourCompleted = true;
        cfg.autoApplyRules = false; // don't shield user's live windows during smoke test
        veil::OverlayManager overlays(engine);
        veil::WindowTracker tracker;
        veil::HotkeyManager hotkeys;
        veil::FloatingPill pill(engine);
        veil::TrayIcon tray;
        veil::MainWindow mw(engine, cfg, overlays, tracker, hotkeys, pill, tray);
        mw.SetPersistEnabled(false);
        if (!mw.Create(hInstance, false, false)) {
            std::printf("[VEIL SMOKE] FAIL: MainWindow Create\n");
            return 1;
        }

        // Cycle all 4 Studio tabs, drive VSync TickFrame loop, verify convergence & capture exclusion
        DWORD mainAff = 0, pillAff = 0;
        veil::GetWindowCaptureAffinity(mw.Handle(), mainAff);
        veil::GetWindowCaptureAffinity(pill.Handle(), pillAff);
        double monHz = veil::GetMonitorRefreshRateHz(mw.Handle());

        veil::FramePacer pacer;
        LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
        ::QueryPerformanceFrequency(&freq);
        int totalFrames = 0;
        double totalRenderSec = 0.0;
        double totalPacedSec = 0.0;
        for (int t = 0; t < 4; ++t) {
            mw.SetActiveTab(static_cast<veil::StudioTab>(t));
            ::UpdateWindow(mw.Handle());
            MSG msg = {};
            int frames = 0;
            LARGE_INTEGER tabStart = {};
            ::QueryPerformanceCounter(&tabStart);
            while (frames < 180 && (mw.IsAnimating() || pill.IsAnimating() || overlays.IsAnimating())) {
                while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    ::TranslateMessage(&msg);
                    ::DispatchMessageW(&msg);
                }
                float dt = pacer.WaitNextFrame(mw.Handle());
                ::QueryPerformanceCounter(&t0);
                if (mw.IsAnimating()) mw.TickFrame(dt);
                if (pill.IsAnimating()) pill.TickFrame(dt);
                if (overlays.IsAnimating()) overlays.TickFrame(dt);
                ::QueryPerformanceCounter(&t1);
                if (freq.QuadPart > 0) {
                    totalRenderSec += static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(freq.QuadPart);
                }
                ++frames;
                ++totalFrames;
            }
            LARGE_INTEGER tabEnd = {};
            ::QueryPerformanceCounter(&tabEnd);
            if (freq.QuadPart > 0 && frames > 1) {
                totalPacedSec += static_cast<double>(tabEnd.QuadPart - tabStart.QuadPart) / static_cast<double>(freq.QuadPart);
            }
            pacer.Reset();
        }

        double avgFrameMs = (totalFrames > 0) ? (totalRenderSec * 1000.0 / totalFrames) : 0.0;
        double measuredFps = (totalPacedSec > 0.001 && totalFrames > 0) ? (totalFrames / totalPacedSec) : 0.0;

        bool animSettled = !mw.IsAnimating() && !pill.IsAnimating() && !overlays.IsAnimating();
        mw.RequestQuit();
        MSG msg = {};
        while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }

        bool ok = (mainAff == WDA_EXCLUDEFROMCAPTURE) &&
                  (pillAff == WDA_EXCLUDEFROMCAPTURE) &&
                  (monHz >= 30.0 && monHz <= 500.0) &&
                  animSettled;
        std::printf("[VEIL SMOKE] MainWindow affinity=0x%02lX, FloatingPill affinity=0x%02lX, Display=%.2fHz, Paced=%.1f FPS (avg render %.2fms over %d frames), AnimSettled=%s -> %s\n",
                    static_cast<unsigned long>(mainAff),
                    static_cast<unsigned long>(pillAff),
                    monHz,
                    measuredFps,
                    avgFrameMs,
                    totalFrames,
                    animSettled ? "YES" : "NO",
                    ok ? "PASS" : "FAIL");
        std::fflush(stdout);
        return ok ? 0 : 1;
    }

    // 6. Single-Instance Mutex (normal interactive launch)
    veil::UniqueHandle singleMutex(::CreateMutexW(nullptr, TRUE, L"Local\\VEIL_SingleInstance_Mutex_v1"));
    if (::GetLastError() == ERROR_ALREADY_EXISTS) {
        UINT actMsg = ::RegisterWindowMessageW(L"VEIL_ActivateExistingInstance");
        if (actMsg != 0) {
            ::PostMessageW(HWND_BROADCAST, actMsg, 0, 0);
        }
        return 0;
    }

    // 7. Load Config & Recover Desktop Icons if previous run crashed while hidden
    veil::VeilConfig config;
    veil::LoadConfig(config);
    bool recoveredIcons = veil::RecoverDesktopIconsIfNeeded(config);
    if (!cli.profile.empty()) {
        config.SelectProfile(cli.profile);
    }

    // Emergency Ctrl+C / shutdown restore hook
    veil::InstallEmergencyCleanupHandler([&config]() {
        if (config.desktopIconsHidden) {
            veil::SetDesktopIconsHidden(false, config);
        }
    });
    auto emergencyGuard = veil::MakeScopeExit([&config]() {
        veil::UninstallEmergencyCleanupHandler();
        if (config.desktopIconsHidden) {
            veil::SetDesktopIconsHidden(false, config);
        }
    });

    // 8. Initialize Direct2D Engine & Launch VEIL Studio
    veil::D2DEngine engine;
    if (!engine.Initialize()) {
        return 1;
    }

    veil::OverlayManager overlays(engine);
    veil::WindowTracker tracker;
    veil::HotkeyManager hotkeys;
    veil::FloatingPill pill(engine);
    veil::TrayIcon tray;

    veil::MainWindow mainWindow(engine, config, overlays, tracker, hotkeys, pill, tray);
    if (!mainWindow.Create(hInstance, cli.minimized, recoveredIcons)) {
        return 1;
    }

    veil::FramePacer pacer;
    MSG msg = {};
    bool running = true;
    while (running) {
        bool anyAnimating = mainWindow.IsAnimating() || pill.IsAnimating() || overlays.IsAnimating();
        if (!anyAnimating) {
            pacer.Reset();
            BOOL gm = ::GetMessageW(&msg, nullptr, 0, 0);
            if (gm <= 0) break;
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        } else {
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    running = false;
                    break;
                }
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            if (!running) break;

            anyAnimating = mainWindow.IsAnimating() || pill.IsAnimating() || overlays.IsAnimating();
            if (anyAnimating) {
                HWND paceHwnd = mainWindow.IsAnimating() ? mainWindow.Handle()
                              : (pill.IsAnimating() ? pill.Handle() : nullptr);
                float dt = pacer.WaitNextFrame(paceHwnd);
                if (mainWindow.IsAnimating()) mainWindow.TickFrame(dt);
                if (pill.IsAnimating()) pill.TickFrame(dt);
                if (overlays.IsAnimating()) overlays.TickFrame(dt);
            }
        }
    }

    return static_cast<int>(msg.wParam);
}
