#include "core/window_tracker.h"

namespace veil {

#ifndef EVENT_OBJECT_CLOAKED
#define EVENT_OBJECT_CLOAKED 0x8017
#endif
#ifndef EVENT_OBJECT_UNCLOAKED
#define EVENT_OBJECT_UNCLOAKED 0x8018
#endif

WindowTracker* WindowTracker::activeInstance_ = nullptr;

namespace {

bool IsShellOrSystemClass(const std::wstring& cls) {
    return cls == L"Progman" ||
           cls == L"WorkerW" ||
           cls == L"Shell_TrayWnd" ||
           cls == L"Shell_SecondaryTrayWnd" ||
           cls == L"Windows.UI.Core.CoreWindow" ||
           cls == L"ApplicationFrameInputSinkWindow" ||
           cls == L"EdgeUiInputTopWndClass" ||
           cls == L"ForegroundStaging";
}

std::wstring QueryProcessBaseName(DWORD pid) {
    if (pid == 0) return {};
    UniqueHandle proc(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!proc.Valid()) return {};
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD len = static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]));
    if (!::QueryFullProcessImageNameW(proc.Get(), 0, buf, &len) || len == 0) {
        return {};
    }
    std::wstring full(buf, len);
    size_t slash = full.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? full.substr(slash + 1) : full;
}

} // namespace

WindowTracker::~WindowTracker() {
    StopHooks();
}

bool WindowTracker::StartHooks(EventCallback callback) {
    StopHooks();
    callback_ = std::move(callback);
    activeInstance_ = this;

    constexpr DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    auto addHook = [&](DWORD minEvt, DWORD maxEvt) {
        HWINEVENTHOOK h = ::SetWinEventHook(minEvt, maxEvt, nullptr, WinEventProc, 0, 0, flags);
        if (h) hooks_.emplace_back(h);
    };

    addHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND);
    addHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND);
    addHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE);
    addHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_NAMECHANGE);
    addHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED);

    if (hooks_.empty()) {
        activeInstance_ = nullptr;
        return false;
    }
    return true;
}

void WindowTracker::StopHooks() {
    hooks_.clear();
    if (activeInstance_ == this) {
        activeInstance_ = nullptr;
    }
    callback_ = nullptr;
}

void CALLBACK WindowTracker::WinEventProc(
    HWINEVENTHOOK /*hWinEventHook*/,
    DWORD event,
    HWND hwnd,
    LONG idObject,
    LONG idChild,
    DWORD /*idEventThread*/,
    DWORD /*dwmsEventTime*/) {
    if (!activeInstance_ || !hwnd) return;
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    activeInstance_->DispatchEvent(event, hwnd);
}

void WindowTracker::DispatchEvent(DWORD event, HWND hwnd) {
    if (!callback_) return;

    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ::GetCurrentProcessId()) return;

    WindowEvent ev;
    ev.hwnd = hwnd;
    switch (event) {
        case EVENT_OBJECT_LOCATIONCHANGE: ev.kind = WindowEventKind::LocationChanged; break;
        case EVENT_SYSTEM_MINIMIZESTART:  ev.kind = WindowEventKind::Minimized; break;
        case EVENT_SYSTEM_MINIMIZEEND:    ev.kind = WindowEventKind::Restored; break;
        case EVENT_SYSTEM_FOREGROUND:     ev.kind = WindowEventKind::ForegroundChanged; break;
        case EVENT_OBJECT_SHOW:           ev.kind = WindowEventKind::Shown; break;
        case EVENT_OBJECT_HIDE:           ev.kind = WindowEventKind::Hidden; break;
        case EVENT_OBJECT_CLOAKED:        ev.kind = WindowEventKind::Cloaked; break;
        case EVENT_OBJECT_UNCLOAKED:      ev.kind = WindowEventKind::Uncloaked; break;
        case EVENT_OBJECT_DESTROY:        ev.kind = WindowEventKind::Destroyed; break;
        case EVENT_OBJECT_NAMECHANGE:     ev.kind = WindowEventKind::TitleChanged; break;
        default:
            return;
    }
    callback_(ev);
}

bool WindowTracker::IsWindowCloaked(HWND hwnd) {
    if (!hwnd) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(::DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return cloaked != 0;
    }
    return false;
}

RECT WindowTracker::GetWindowVisibleBounds(HWND hwnd) {
    RECT rc = {};
    if (!hwnd || !::IsWindow(hwnd)) return rc;
    if (SUCCEEDED(::DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        if (rc.right > rc.left && rc.bottom > rc.top) {
            return rc;
        }
    }
    ::GetWindowRect(hwnd, &rc);
    return rc;
}

bool WindowTracker::IsWindowEligible(HWND hwnd) {
    if (!hwnd || !::IsWindow(hwnd)) return false;
    if (!::IsWindowVisible(hwnd)) return false;

    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == ::GetCurrentProcessId()) return false;

    LONG_PTR exStyle = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) return false;
    if (::GetWindow(hwnd, GW_OWNER) != nullptr) return false;

    if (IsWindowCloaked(hwnd)) return false;

    wchar_t clsBuf[128] = {};
    int clsLen = ::GetClassNameW(hwnd, clsBuf, static_cast<int>(sizeof(clsBuf) / sizeof(clsBuf[0])));
    if (clsLen > 0 && IsShellOrSystemClass(std::wstring(clsBuf, static_cast<size_t>(clsLen)))) {
        return false;
    }

    int titleLen = ::GetWindowTextLengthW(hwnd);
    if (titleLen <= 0) return false;

    if (!::IsIconic(hwnd)) {
        RECT rc = GetWindowVisibleBounds(hwnd);
        if ((rc.right - rc.left) < 40 || (rc.bottom - rc.top) < 30) return false;
    }
    return true;
}

bool WindowTracker::QueryWindowInfo(HWND hwnd, WindowInfo& out) {
    if (!hwnd || !::IsWindow(hwnd)) return false;
    out = WindowInfo{};
    out.hwnd = hwnd;
    ::GetWindowThreadProcessId(hwnd, &out.pid);
    out.visible = ::IsWindowVisible(hwnd) != FALSE;
    out.minimized = ::IsIconic(hwnd) != FALSE;
    out.cloaked = IsWindowCloaked(hwnd);
    out.bounds = GetWindowVisibleBounds(hwnd);

    int titleLen = ::GetWindowTextLengthW(hwnd);
    if (titleLen > 0) {
        std::wstring title(static_cast<size_t>(titleLen) + 1, L'\0');
        int copied = ::GetWindowTextW(hwnd, title.data(), titleLen + 1);
        title.resize(static_cast<size_t>(copied > 0 ? copied : 0));
        out.titleW = std::move(title);
        out.title = WideToUtf8(out.titleW);
    }

    out.processNameW = QueryProcessBaseName(out.pid);
    out.processName = WideToUtf8(out.processNameW);
    return true;
}

std::vector<WindowInfo> WindowTracker::EnumerateTopLevelWindows() {
    struct Ctx {
        std::vector<WindowInfo> list;
    } ctx;

    ::EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lParam);
        if (IsWindowEligible(hwnd)) {
            WindowInfo info;
            if (QueryWindowInfo(hwnd, info) && !info.titleW.empty()) {
                c->list.push_back(std::move(info));
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    return ctx.list;
}

const AutoRule* WindowTracker::MatchWindowRule(const WindowInfo& win, const std::vector<AutoRule>& rules) {
    for (const auto& rule : rules) {
        if (!rule.enabled) continue;
        std::string procPat = TrimAscii(rule.processPattern);
        std::string titlePat = TrimAscii(rule.titlePattern);
        if (procPat.empty() && titlePat.empty()) continue;

        bool procOk = true;
        if (!procPat.empty()) {
            std::wstring wp = Utf8ToWide(procPat);
            std::wstring wn = !win.processNameW.empty() ? win.processNameW : Utf8ToWide(win.processName);
            procOk = MatchPatternInsensitive(wp, wn);
        }

        bool titleOk = true;
        if (!titlePat.empty()) {
            std::wstring tp = Utf8ToWide(titlePat);
            std::wstring wt = !win.titleW.empty() ? win.titleW : Utf8ToWide(win.title);
            titleOk = MatchPatternInsensitive(tp, wt);
        }

        if (procOk && titleOk) {
            return &rule;
        }
    }
    return nullptr;
}

StyleSettings WindowTracker::ResolveEffectiveStyle(const StyleSettings& base, const AutoRule* rule) {
    StyleSettings eff = base;
    if (!rule) return eff;
    if (!rule->useDefaultStyle) eff.style = rule->styleOverride;
    if (rule->useCustomColor) eff.primaryColor = rule->customColor;
    if (rule->useCustomOpacity) eff.opacity = std::clamp(rule->customOpacity, 0.15f, 1.0f);
    return eff;
}

} // namespace veil
