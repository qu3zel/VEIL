#include "core/desktop_ops.h"

#include <cstdio>

namespace veil {

namespace {

std::function<void()> gEmergencyCallback;

BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
    switch (ctrlType) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            if (gEmergencyCallback) {
                gEmergencyCallback();
            }
            return FALSE;
        default:
            return FALSE;
    }
}

UINT QueryMonitorDpi(HMONITOR hMon) noexcept {
    static HMODULE shcore = ::LoadLibraryW(L"shcore.dll");
    if (shcore) {
        using GetDpiForMonFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        auto fn = reinterpret_cast<GetDpiForMonFn>(
            reinterpret_cast<void*>(::GetProcAddress(shcore, "GetDpiForMonitor")));
        if (fn) {
            UINT dpiX = 96, dpiY = 96;
            if (SUCCEEDED(fn(hMon, 0 /*MDT_EFFECTIVE_DPI*/, &dpiX, &dpiY)) && dpiX >= 48) {
                return dpiX;
            }
        }
    }
    return GetSystemDpiSafe();
}

} // namespace

// ============================================================================
// Multi-Monitor & Bounds Clamping
// ============================================================================

std::vector<MonitorInfo> EnumerateMonitors() {
    std::vector<MonitorInfo> out;
    ::EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR hMon, HDC, LPRECT, LPARAM lParam) -> BOOL {
            auto* vec = reinterpret_cast<std::vector<MonitorInfo>*>(lParam);
            MONITORINFO mi = {};
            mi.cbSize = sizeof(mi);
            if (::GetMonitorInfoW(hMon, &mi)) {
                MonitorInfo info;
                info.hMonitor = hMon;
                info.bounds = mi.rcMonitor;
                info.workArea = mi.rcWork;
                info.dpi = QueryMonitorDpi(hMon);
                info.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
                vec->push_back(info);
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&out));

    if (out.empty()) {
        MonitorInfo fallback;
        fallback.bounds = {0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN)};
        fallback.workArea = fallback.bounds;
        fallback.dpi = GetSystemDpiSafe();
        fallback.isPrimary = true;
        out.push_back(fallback);
    }
    return out;
}

RECT GetVirtualScreenRect() {
    RECT rc = {};
    rc.left = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    rc.top = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int h = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (w <= 0) w = ::GetSystemMetrics(SM_CXSCREEN);
    if (h <= 0) h = ::GetSystemMetrics(SM_CYSCREEN);
    rc.right = rc.left + w;
    rc.bottom = rc.top + h;
    return rc;
}

RECT ClampRectToBounds(RECT rc, const RECT& bounds, int minWidth, int minHeight) noexcept {
    int bw = std::max(1, static_cast<int>(bounds.right - bounds.left));
    int bh = std::max(1, static_cast<int>(bounds.bottom - bounds.top));
    int effMinW = std::min(std::max(1, minWidth), bw);
    int effMinH = std::min(std::max(1, minHeight), bh);

    int w = std::clamp(static_cast<int>(rc.right - rc.left), effMinW, bw);
    int h = std::clamp(static_cast<int>(rc.bottom - rc.top), effMinH, bh);

    int left = std::clamp(static_cast<int>(rc.left), static_cast<int>(bounds.left), static_cast<int>(bounds.right) - w);
    int top = std::clamp(static_cast<int>(rc.top), static_cast<int>(bounds.top), static_cast<int>(bounds.bottom) - h);

    return RECT{left, top, left + w, top + h};
}

RECT ClampRectToVirtualScreen(RECT rc, int minWidth, int minHeight) {
    return ClampRectToBounds(rc, GetVirtualScreenRect(), minWidth, minHeight);
}

RECT ClampRectToNearestMonitor(RECT rc, bool useWorkArea, int minWidth, int minHeight) {
    HMONITOR hMon = ::MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (hMon && ::GetMonitorInfoW(hMon, &mi)) {
        const RECT& area = useWorkArea ? mi.rcWork : mi.rcMonitor;
        return ClampRectToBounds(rc, area, minWidth, minHeight);
    }
    return ClampRectToVirtualScreen(rc, minWidth, minHeight);
}

// ============================================================================
// Desktop Icon Hide / Restore & Recovery
// ============================================================================

HWND FindDesktopListView() {
    // 1. Primary path: Progman -> SHELLDLL_DefView -> SysListView32
    HWND progman = ::FindWindowW(L"Progman", nullptr);
    if (progman) {
        HWND defView = ::FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
        if (defView) {
            HWND lv = ::FindWindowExW(defView, nullptr, L"SysListView32", nullptr);
            if (lv) return lv;
        }
    }

    // 2. Fallback: Raised WorkerW desktop host (Windows 10/11 slideshow / wallpaper engine)
    HWND found = nullptr;
    ::EnumWindows([](HWND top, LPARAM lParam) -> BOOL {
        wchar_t cls[64] = {};
        if (::GetClassNameW(top, cls, 64) > 0 && std::wcscmp(cls, L"WorkerW") == 0) {
            HWND defView = ::FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr);
            if (defView) {
                HWND lv = ::FindWindowExW(defView, nullptr, L"SysListView32", nullptr);
                if (lv) {
                    *reinterpret_cast<HWND*>(lParam) = lv;
                    return FALSE;
                }
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));

    return found;
}

bool AreDesktopIconsVisible() {
    HWND lv = FindDesktopListView();
    if (!lv) return true;
    return ::IsWindowVisible(lv) != FALSE;
}

bool SetDesktopIconsHidden(bool hide, VeilConfig& cfg, const std::wstring& configPath) {
    HWND lv = FindDesktopListView();
    if (!lv) return false;

    if (hide) {
        cfg.desktopIconsHidden = true;
        SaveConfig(cfg, configPath);
        ::ShowWindow(lv, SW_HIDE);
        return true;
    } else {
        ::ShowWindow(lv, SW_SHOWNA);
        if (!::IsWindowVisible(lv)) {
            ::ShowWindow(lv, SW_SHOW);
        }
        cfg.desktopIconsHidden = false;
        SaveConfig(cfg, configPath);
        return true;
    }
}

bool RecoverDesktopIconsIfNeeded(VeilConfig& cfg, const std::wstring& configPath) {
    if (!cfg.desktopIconsHidden) return false;
    HWND lv = FindDesktopListView();
    if (lv) {
        ::ShowWindow(lv, SW_SHOWNA);
        if (!::IsWindowVisible(lv)) {
            ::ShowWindow(lv, SW_SHOW);
        }
    }
    cfg.desktopIconsHidden = false;
    SaveConfig(cfg, configPath);
    return true;
}

void InstallEmergencyCleanupHandler(std::function<void()> callback) {
    gEmergencyCallback = std::move(callback);
    ::SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
}

void UninstallEmergencyCleanupHandler() {
    ::SetConsoleCtrlHandler(ConsoleCtrlHandler, FALSE);
    gEmergencyCallback = nullptr;
}

// ============================================================================
// Global Hotkey Parsing & Management
// ============================================================================

namespace {

bool ParseKeyToken(std::string_view low, UINT& outVk) noexcept {
    if (low.size() == 1) {
        char c = low[0];
        if (c >= 'a' && c <= 'z') {
            outVk = static_cast<UINT>('A' + (c - 'a'));
            return true;
        }
        if (c >= '0' && c <= '9') {
            outVk = static_cast<UINT>(c);
            return true;
        }
        return false;
    }
    if (low[0] == 'f' && low.size() >= 2 && low.size() <= 3) {
        int fn = 0;
        for (size_t i = 1; i < low.size(); ++i) {
            if (low[i] < '0' || low[i] > '9') return false;
            fn = fn * 10 + (low[i] - '0');
        }
        if (fn >= 1 && fn <= 24) {
            outVk = static_cast<UINT>(VK_F1 + (fn - 1));
            return true;
        }
        return false;
    }

    if (low == "space")  { outVk = VK_SPACE; return true; }
    if (low == "tab")    { outVk = VK_TAB; return true; }
    if (low == "enter" || low == "return") { outVk = VK_RETURN; return true; }
    if (low == "esc" || low == "escape")   { outVk = VK_ESCAPE; return true; }
    if (low == "home")   { outVk = VK_HOME; return true; }
    if (low == "end")    { outVk = VK_END; return true; }
    if (low == "insert" || low == "ins")   { outVk = VK_INSERT; return true; }
    if (low == "delete" || low == "del")   { outVk = VK_DELETE; return true; }
    if (low == "pgup" || low == "pageup")  { outVk = VK_PRIOR; return true; }
    if (low == "pgdn" || low == "pagedown"){ outVk = VK_NEXT; return true; }
    if (low == "left")   { outVk = VK_LEFT; return true; }
    if (low == "right")  { outVk = VK_RIGHT; return true; }
    if (low == "up")     { outVk = VK_UP; return true; }
    if (low == "down")   { outVk = VK_DOWN; return true; }
    if (low == "pause")  { outVk = VK_PAUSE; return true; }
    if (low == "backspace") { outVk = VK_BACK; return true; }
    return false;
}

std::string FormatVkName(UINT vk) {
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "F%u", vk - VK_F1 + 1);
        return std::string(buf);
    }
    switch (vk) {
        case VK_SPACE:  return "Space";
        case VK_TAB:    return "Tab";
        case VK_RETURN: return "Enter";
        case VK_ESCAPE: return "Esc";
        case VK_HOME:   return "Home";
        case VK_END:    return "End";
        case VK_INSERT: return "Insert";
        case VK_DELETE: return "Delete";
        case VK_PRIOR:  return "PgUp";
        case VK_NEXT:   return "PgDn";
        case VK_LEFT:   return "Left";
        case VK_RIGHT:  return "Right";
        case VK_UP:     return "Up";
        case VK_DOWN:   return "Down";
        case VK_PAUSE:  return "Pause";
        case VK_BACK:   return "Backspace";
        default:        return {};
    }
}

} // namespace

bool ParseHotkeyString(std::string_view text, HotkeySpec& out) {
    out = HotkeySpec{};
    std::string trimmed = TrimAscii(text);
    if (trimmed.empty()) return false;

    UINT mods = 0;
    UINT vk = 0;
    bool hasKey = false;

    size_t pos = 0;
    while (pos <= trimmed.size()) {
        size_t plus = trimmed.find('+', pos);
        std::string part = TrimAscii(
            plus == std::string::npos ? std::string_view(trimmed).substr(pos)
                                      : std::string_view(trimmed).substr(pos, plus - pos));
        if (part.empty()) return false;
        std::string low = ToLowerAscii(part);

        if (low == "ctrl" || low == "control") {
            mods |= MOD_CONTROL;
        } else if (low == "alt") {
            mods |= MOD_ALT;
        } else if (low == "shift") {
            mods |= MOD_SHIFT;
        } else if (low == "win" || low == "super") {
            mods |= MOD_WIN;
        } else {
            if (hasKey) return false;
            if (!ParseKeyToken(low, vk)) return false;
            hasKey = true;
        }

        if (plus == std::string::npos) break;
        pos = plus + 1;
    }

    if (!hasKey || mods == 0) return false;
    out.modifiers = mods;
    out.vk = vk;
    out.valid = true;
    return true;
}

std::string FormatHotkeyString(const HotkeySpec& spec) {
    if (!spec.valid || spec.vk == 0) return {};
    std::string keyName = FormatVkName(spec.vk);
    if (keyName.empty()) return {};

    std::string out;
    if (spec.modifiers & MOD_CONTROL) out += "Ctrl+";
    if (spec.modifiers & MOD_ALT)     out += "Alt+";
    if (spec.modifiers & MOD_SHIFT)   out += "Shift+";
    if (spec.modifiers & MOD_WIN)     out += "Win+";
    out += keyName;
    return out;
}

bool IsHotkeyHeldAsync(const HotkeySpec& spec) noexcept {
    if (!spec.valid || spec.vk == 0) return false;
    auto down = [](int vk) noexcept -> bool {
        return (::GetAsyncKeyState(vk) & 0x8000) != 0;
    };
    if ((spec.modifiers & MOD_CONTROL) && !down(VK_CONTROL)) return false;
    if ((spec.modifiers & MOD_ALT)     && !down(VK_MENU))    return false;
    if ((spec.modifiers & MOD_SHIFT)   && !down(VK_SHIFT))   return false;
    if ((spec.modifiers & MOD_WIN)     && !(down(VK_LWIN) || down(VK_RWIN))) return false;
    return down(static_cast<int>(spec.vk));
}

HotkeyManager::~HotkeyManager() {
    UnregisterAll();
}

void HotkeyManager::UnregisterAll() {
    for (int i = 0; i < 5; ++i) {
        if (hwnd_ && slots_[i].registered) {
            ::UnregisterHotKey(hwnd_, static_cast<int>(slots_[i].id));
        }
        slots_[i].registered = false;
        slots_[i].conflict = false;
    }
}

void HotkeyManager::RegisterOne(HotkeyId id, std::string_view text) {
    int idx = static_cast<int>(id) - 1;
    if (idx < 0 || idx >= 5) return;
    slots_[idx] = HotkeyRegStatus{};
    slots_[idx].id = id;

    HotkeySpec spec;
    if (!ParseHotkeyString(text, spec)) {
        slots_[idx].conflict = !TrimAscii(text).empty();
        return;
    }
    slots_[idx].spec = spec;

    if (!hwnd_ || !::IsWindow(hwnd_)) return;

    // PeekHold doesn't need MOD_NOREPEAT blocked if user holds it, though MOD_NOREPEAT avoids spam
    UINT regMods = spec.modifiers | MOD_NOREPEAT;
    if (::RegisterHotKey(hwnd_, static_cast<int>(id), regMods, spec.vk)) {
        slots_[idx].registered = true;
        slots_[idx].conflict = false;
    } else {
        slots_[idx].registered = false;
        slots_[idx].conflict = true;
    }
}

void HotkeyManager::ApplyConfig(const HotkeyConfig& cfg) {
    UnregisterAll();
    RegisterOne(HotkeyId::PanicToggle, cfg.panicToggle);
    RegisterOne(HotkeyId::RegionSnip, cfg.regionSnip);
    RegisterOne(HotkeyId::WindowPicker, cfg.windowPicker);
    RegisterOne(HotkeyId::PeekHold, cfg.peekHold);
    RegisterOne(HotkeyId::DesktopIconsToggle, cfg.desktopIconsToggle);
}

bool HotkeyManager::IsRegistered(HotkeyId id) const noexcept {
    int idx = static_cast<int>(id) - 1;
    return (idx >= 0 && idx < 5) ? slots_[idx].registered : false;
}

bool HotkeyManager::HasConflict(HotkeyId id) const noexcept {
    int idx = static_cast<int>(id) - 1;
    return (idx >= 0 && idx < 5) ? slots_[idx].conflict : false;
}

HotkeySpec HotkeyManager::GetSpec(HotkeyId id) const noexcept {
    int idx = static_cast<int>(id) - 1;
    return (idx >= 0 && idx < 5) ? slots_[idx].spec : HotkeySpec{};
}

} // namespace veil
