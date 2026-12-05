#pragma once

#include "core/common.h"
#include "core/manifest.h"

#include <functional>
#include <string>
#include <vector>

namespace veil {

struct WindowInfo {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    std::wstring processNameW;
    std::wstring titleW;
    std::string processName;
    std::string title;
    RECT bounds = {};
    bool visible = false;
    bool minimized = false;
    bool cloaked = false;
};

enum class WindowEventKind {
    LocationChanged,
    Minimized,
    Restored,
    ForegroundChanged,
    Shown,
    Hidden,
    Cloaked,
    Uncloaked,
    Destroyed,
    TitleChanged
};

struct WindowEvent {
    WindowEventKind kind = WindowEventKind::LocationChanged;
    HWND hwnd = nullptr;
};

class WindowTracker {
public:
    using EventCallback = std::function<void(const WindowEvent&)>;

    WindowTracker() = default;
    ~WindowTracker();

    WindowTracker(const WindowTracker&) = delete;
    WindowTracker& operator=(const WindowTracker&) = delete;

    bool StartHooks(EventCallback callback);
    void StopHooks();
    bool IsHookActive() const noexcept { return !hooks_.empty(); }

    static bool IsWindowEligible(HWND hwnd);
    static bool QueryWindowInfo(HWND hwnd, WindowInfo& out);
    static RECT GetWindowVisibleBounds(HWND hwnd);
    static bool IsWindowCloaked(HWND hwnd);
    static std::vector<WindowInfo> EnumerateTopLevelWindows();

    // Pure rule matching engine (deterministic & unit-testable)
    static const AutoRule* MatchWindowRule(const WindowInfo& win, const std::vector<AutoRule>& rules);
    static StyleSettings ResolveEffectiveStyle(const StyleSettings& base, const AutoRule* rule);

private:
    static void CALLBACK WinEventProc(
        HWINEVENTHOOK hWinEventHook,
        DWORD event,
        HWND hwnd,
        LONG idObject,
        LONG idChild,
        DWORD idEventThread,
        DWORD dwmsEventTime);

    void DispatchEvent(DWORD event, HWND hwnd);

    std::vector<UniqueWinEventHook> hooks_;
    EventCallback callback_;
    static WindowTracker* activeInstance_;
};

} // namespace veil
