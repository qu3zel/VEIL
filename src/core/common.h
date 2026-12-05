#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Safe Windows 10/11 constant guards across SDK versions
#ifndef WDA_NONE
#define WDA_NONE 0x00000000
#endif
#ifndef WDA_MONITOR
#define WDA_MONITOR 0x00000001
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace veil {

inline constexpr const wchar_t* kAppName = L"VEIL";
inline constexpr const char* kAppVersion = "1.0.0";
inline constexpr int kIconResId = 101;

// DWM attribute numeric constants (safe on older SDK headers)
inline constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
inline constexpr DWORD kDwmwaWindowCornerPreference = 33;
inline constexpr DWORD kDwmwaBorderColor = 34;
inline constexpr DWORD kDwmwaSystemBackdropType = 38;
inline constexpr DWORD kDwmwcpRound = 2;
inline constexpr DWORD kDwmwcpRoundSmall = 3;
inline constexpr DWORD kDwmwcpDoNotRound = 1;

// Custom application messages
inline constexpr UINT kWmTrayIcon = WM_APP + 101;
inline constexpr UINT kWmActivateExisting = WM_APP + 102;
inline constexpr UINT kWmWinEventNotify = WM_APP + 103;
inline constexpr UINT kWmRegionSnipDone = WM_APP + 104;
inline constexpr UINT kWmWindowPickDone = WM_APP + 105;

// ============================================================================
// RAII Wrappers
// ============================================================================

struct KernelHandleCloser {
    void operator()(HANDLE h) const noexcept {
        if (h != nullptr && h != INVALID_HANDLE_VALUE) {
            ::CloseHandle(h);
        }
    }
};

class UniqueHandle {
public:
    UniqueHandle() noexcept = default;
    explicit UniqueHandle(HANDLE h) noexcept : handle_(h) {}
    ~UniqueHandle() noexcept { Reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.Release()) {}
    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            Reset(other.Release());
        }
        return *this;
    }

    HANDLE Get() const noexcept { return handle_; }
    bool Valid() const noexcept { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }
    explicit operator bool() const noexcept { return Valid(); }

    HANDLE Release() noexcept {
        HANDLE tmp = handle_;
        handle_ = nullptr;
        return tmp;
    }

    void Reset(HANDLE h = nullptr) noexcept {
        if (Valid()) {
            ::CloseHandle(handle_);
        }
        handle_ = h;
    }

private:
    HANDLE handle_ = nullptr;
};

template <typename T>
class UniqueGdiObj {
public:
    UniqueGdiObj() noexcept = default;
    explicit UniqueGdiObj(T obj) noexcept : obj_(obj) {}
    ~UniqueGdiObj() noexcept { Reset(); }

    UniqueGdiObj(const UniqueGdiObj&) = delete;
    UniqueGdiObj& operator=(const UniqueGdiObj&) = delete;

    UniqueGdiObj(UniqueGdiObj&& other) noexcept : obj_(other.Release()) {}
    UniqueGdiObj& operator=(UniqueGdiObj&& other) noexcept {
        if (this != &other) {
            Reset(other.Release());
        }
        return *this;
    }

    T Get() const noexcept { return obj_; }
    explicit operator bool() const noexcept { return obj_ != nullptr; }

    T Release() noexcept {
        T tmp = obj_;
        obj_ = nullptr;
        return tmp;
    }

    void Reset(T obj = nullptr) noexcept {
        if (obj_ != nullptr) {
            ::DeleteObject(obj_);
        }
        obj_ = obj;
    }

private:
    T obj_ = nullptr;
};

class UniqueDc {
public:
    UniqueDc() noexcept = default;
    explicit UniqueDc(HDC dc) noexcept : dc_(dc) {}
    ~UniqueDc() noexcept { Reset(); }

    UniqueDc(const UniqueDc&) = delete;
    UniqueDc& operator=(const UniqueDc&) = delete;
    UniqueDc(UniqueDc&& other) noexcept : dc_(other.Release()) {}
    UniqueDc& operator=(UniqueDc&& other) noexcept {
        if (this != &other) Reset(other.Release());
        return *this;
    }

    HDC Get() const noexcept { return dc_; }
    explicit operator bool() const noexcept { return dc_ != nullptr; }
    HDC Release() noexcept {
        HDC tmp = dc_;
        dc_ = nullptr;
        return tmp;
    }
    void Reset(HDC dc = nullptr) noexcept {
        if (dc_ != nullptr) ::DeleteDC(dc_);
        dc_ = dc;
    }

private:
    HDC dc_ = nullptr;
};

class UniqueIcon {
public:
    UniqueIcon() noexcept = default;
    explicit UniqueIcon(HICON icon) noexcept : icon_(icon) {}
    ~UniqueIcon() noexcept { Reset(); }

    UniqueIcon(const UniqueIcon&) = delete;
    UniqueIcon& operator=(const UniqueIcon&) = delete;
    UniqueIcon(UniqueIcon&& other) noexcept : icon_(other.Release()) {}
    UniqueIcon& operator=(UniqueIcon&& other) noexcept {
        if (this != &other) Reset(other.Release());
        return *this;
    }

    HICON Get() const noexcept { return icon_; }
    explicit operator bool() const noexcept { return icon_ != nullptr; }
    HICON Release() noexcept {
        HICON tmp = icon_;
        icon_ = nullptr;
        return tmp;
    }
    void Reset(HICON icon = nullptr) noexcept {
        if (icon_ != nullptr) ::DestroyIcon(icon_);
        icon_ = icon;
    }

private:
    HICON icon_ = nullptr;
};

class UniqueWinEventHook {
public:
    UniqueWinEventHook() noexcept = default;
    explicit UniqueWinEventHook(HWINEVENTHOOK hook) noexcept : hook_(hook) {}
    ~UniqueWinEventHook() noexcept { Reset(); }

    UniqueWinEventHook(const UniqueWinEventHook&) = delete;
    UniqueWinEventHook& operator=(const UniqueWinEventHook&) = delete;
    UniqueWinEventHook(UniqueWinEventHook&& other) noexcept : hook_(other.Release()) {}
    UniqueWinEventHook& operator=(UniqueWinEventHook&& other) noexcept {
        if (this != &other) Reset(other.Release());
        return *this;
    }

    HWINEVENTHOOK Get() const noexcept { return hook_; }
    explicit operator bool() const noexcept { return hook_ != nullptr; }
    HWINEVENTHOOK Release() noexcept {
        HWINEVENTHOOK tmp = hook_;
        hook_ = nullptr;
        return tmp;
    }
    void Reset(HWINEVENTHOOK hook = nullptr) noexcept {
        if (hook_ != nullptr) ::UnhookWinEvent(hook_);
        hook_ = hook;
    }

private:
    HWINEVENTHOOK hook_ = nullptr;
};

// Lightweight dependency-free COM smart pointer (works identically on MSVC and MinGW)
template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ComPtr(std::nullptr_t) noexcept {}
    explicit ComPtr(T* ptr) noexcept : ptr_(ptr) {}
    ComPtr(const ComPtr& other) noexcept : ptr_(other.ptr_) {
        if (ptr_) ptr_->AddRef();
    }
    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }
    ~ComPtr() noexcept { Reset(); }

    ComPtr& operator=(std::nullptr_t) noexcept {
        Reset();
        return *this;
    }
    ComPtr& operator=(const ComPtr& other) noexcept {
        if (this != &other) {
            T* prev = ptr_;
            ptr_ = other.ptr_;
            if (ptr_) ptr_->AddRef();
            if (prev) prev->Release();
        }
        return *this;
    }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            Reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    T** Put() noexcept {
        Reset();
        return &ptr_;
    }

    void** PutVoid() noexcept {
        Reset();
        return reinterpret_cast<void**>(&ptr_);
    }

    void Reset() noexcept {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

private:
    T* ptr_ = nullptr;
};

template <typename Fn>
class ScopeExit {
public:
    explicit ScopeExit(Fn&& fn) noexcept : fn_(std::forward<Fn>(fn)), active_(true) {}
    ~ScopeExit() noexcept {
        if (active_) fn_();
    }
    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
    void Dismiss() noexcept { active_ = false; }

private:
    Fn fn_;
    bool active_;
};

template <typename Fn>
ScopeExit<Fn> MakeScopeExit(Fn&& fn) noexcept {
    return ScopeExit<Fn>(std::forward<Fn>(fn));
}

// ============================================================================
// UTF-8 / UTF-16 & Text Utilities
// ============================================================================

inline bool Utf8ToWideStrict(std::string_view utf8, std::wstring& out) {
    out.clear();
    if (utf8.empty()) return true;
    int len = ::MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return false;
    out.resize(static_cast<size_t>(len));
    int written = ::MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), out.data(), len);
    return written == len;
}

inline std::wstring Utf8ToWide(std::string_view utf8) {
    std::wstring out;
    if (utf8.empty()) return out;
    int len = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return out;
    out.resize(static_cast<size_t>(len));
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), len);
    return out;
}

inline std::string WideToUtf8(std::wstring_view wide) {
    std::string out;
    if (wide.empty()) return out;
    int len = ::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return out;
    out.resize(static_cast<size_t>(len));
    ::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), len, nullptr, nullptr);
    return out;
}

inline std::wstring ToLowerWide(std::wstring_view input) {
    std::wstring res(input);
    if (!res.empty()) {
        ::CharLowerBuffW(res.data(), static_cast<DWORD>(res.size()));
    }
    return res;
}

inline std::string ToLowerAscii(std::string_view input) {
    std::string res(input);
    for (char& ch : res) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return res;
}

inline std::string TrimAscii(std::string_view input) {
    size_t start = 0;
    while (start < input.size() && (input[start] == ' ' || input[start] == '\t' || input[start] == '\r' || input[start] == '\n')) {
        ++start;
    }
    size_t end = input.size();
    while (end > start && (input[end - 1] == ' ' || input[end - 1] == '\t' || input[end - 1] == '\r' || input[end - 1] == '\n')) {
        --end;
    }
    return std::string(input.substr(start, end - start));
}

// Fast wildcard matcher (* and ?) on lowercase wide strings
inline bool WildcardMatchWide(std::wstring_view pattern, std::wstring_view text) {
    size_t pi = 0;
    size_t ti = 0;
    size_t starIdx = std::wstring_view::npos;
    size_t matchIdx = 0;

    while (ti < text.size()) {
        if (pi < pattern.size() && (pattern[pi] == L'?' || pattern[pi] == text[ti])) {
            ++pi;
            ++ti;
        } else if (pi < pattern.size() && pattern[pi] == L'*') {
            starIdx = pi++;
            matchIdx = ti;
        } else if (starIdx != std::wstring_view::npos) {
            pi = starIdx + 1;
            ti = ++matchIdx;
        } else {
            return false;
        }
    }
    while (pi < pattern.size() && pattern[pi] == L'*') {
        ++pi;
    }
    return pi == pattern.size();
}

// Matches pattern against text (case-insensitive): if pattern contains '*' or '?', uses wildcard;
// otherwise checks substring containment.
inline bool MatchPatternInsensitive(std::wstring_view pattern, std::wstring_view text) {
    if (pattern.empty()) return true;
    std::wstring lp = ToLowerWide(pattern);
    std::wstring lt = ToLowerWide(text);
    if (lp.find(L'*') != std::wstring::npos || lp.find(L'?') != std::wstring::npos) {
        return WildcardMatchWide(lp, lt);
    }
    return lt.find(lp) != std::wstring::npos;
}

// ============================================================================
// High-DPI Helpers (Per-Monitor V2)
// ============================================================================

inline void EnablePerMonitorDpiV2() noexcept {
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetDpiCtxFn>(
            reinterpret_cast<void*>(::GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (fn) {
            if (fn(reinterpret_cast<DPI_AWARENESS_CONTEXT>(-4))) {
                return;
            }
        }
    }
    ::SetProcessDPIAware();
}

inline UINT GetDpiForWindowSafe(HWND hwnd) noexcept {
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd) {
        using GetDpiForWndFn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<GetDpiForWndFn>(
            reinterpret_cast<void*>(::GetProcAddress(user32, "GetDpiForWindow")));
        if (fn) {
            UINT dpi = fn(hwnd);
            if (dpi >= 48 && dpi <= 960) return dpi;
        }
    }
    HDC screenDc = ::GetDC(nullptr);
    UINT dpi = 96;
    if (screenDc) {
        int lx = ::GetDeviceCaps(screenDc, LOGPIXELSX);
        if (lx > 0) dpi = static_cast<UINT>(lx);
        ::ReleaseDC(nullptr, screenDc);
    }
    return dpi;
}

inline UINT GetSystemDpiSafe() noexcept {
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (user32) {
        using GetDpiForSysFn = UINT(WINAPI*)();
        auto fn = reinterpret_cast<GetDpiForSysFn>(
            reinterpret_cast<void*>(::GetProcAddress(user32, "GetDpiForSystem")));
        if (fn) {
            UINT dpi = fn();
            if (dpi >= 48 && dpi <= 960) return dpi;
        }
    }
    return GetDpiForWindowSafe(nullptr);
}

inline int ClampUiScalePercent(int pct) noexcept {
    if (pct < 80) return 80;
    if (pct > 130) return 130;
    return pct;
}

inline float EffectiveScale(UINT dpi, int uiScalePercent = 100) noexcept {
    return (static_cast<float>(dpi) / 96.0f) * (static_cast<float>(ClampUiScalePercent(uiScalePercent)) / 100.0f);
}

inline int DipToPx(float dip, UINT dpi, int uiScalePercent = 100) noexcept {
    return static_cast<int>(std::lround(dip * EffectiveScale(dpi, uiScalePercent)));
}

inline float PxToDip(int px, UINT dpi, int uiScalePercent = 100) noexcept {
    float s = EffectiveScale(dpi, uiScalePercent);
    return s > 0.01f ? static_cast<float>(px) / s : static_cast<float>(px);
}

// ============================================================================
// Capture Privacy & DWM Helpers
// ============================================================================

inline bool SetWindowCaptureExclusion(HWND hwnd, bool exclude) noexcept {
    if (!hwnd || !::IsWindow(hwnd)) return false;
    DWORD affinity = exclude ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
    if (::SetWindowDisplayAffinity(hwnd, affinity)) {
        return true;
    }
    if (exclude) {
        return ::SetWindowDisplayAffinity(hwnd, WDA_MONITOR) != FALSE;
    }
    return false;
}

inline bool GetWindowCaptureAffinity(HWND hwnd, DWORD& outAffinity) noexcept {
    outAffinity = WDA_NONE;
    if (!hwnd || !::IsWindow(hwnd)) return false;
    return ::GetWindowDisplayAffinity(hwnd, &outAffinity) != FALSE;
}

inline void ApplyDwmFramelessStyle(HWND hwnd, bool rounded = true, COLORREF borderColor = RGB(42, 54, 78)) noexcept {
    if (!hwnd) return;
    BOOL dark = TRUE;
    ::DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));
    DWORD corner = rounded ? kDwmwcpRound : kDwmwcpDoNotRound;
    ::DwmSetWindowAttribute(hwnd, kDwmwaWindowCornerPreference, &corner, sizeof(corner));
    ::DwmSetWindowAttribute(hwnd, kDwmwaBorderColor, &borderColor, sizeof(borderColor));
}

// ============================================================================
// Color & HSV Conversion Helpers (0xAARRGGBB)
// ============================================================================

inline uint32_t MakeArgb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) noexcept {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) |
           static_cast<uint32_t>(b);
}

inline float LerpFloat(float a, float b, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    return a + (b - a) * t;
}

inline bool SmoothToward(float& value, float target, float dtSec, float speed = 18.0f, float eps = 0.002f) noexcept {
    float diff = target - value;
    if (std::fabs(diff) <= eps) {
        bool changed = (value != target);
        value = target;
        return changed;
    }
    float alpha = 1.0f - std::exp(-speed * std::clamp(dtSec, 0.0005f, 0.05f));
    value += diff * alpha;
    if (std::fabs(target - value) <= eps) {
        value = target;
    }
    return true;
}

// ============================================================================
// Display Refresh Rate (Hz) & VSync-Locked Frame Pacer
// ============================================================================

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

inline double GetDwmRefreshRateHz() noexcept {
    DWM_TIMING_INFO ti = {};
    ti.cbSize = sizeof(ti);
    if (SUCCEEDED(::DwmGetCompositionTimingInfo(nullptr, &ti)) &&
        ti.rateRefresh.uiDenominator > 0 && ti.rateRefresh.uiNumerator > 0) {
        double hz = static_cast<double>(ti.rateRefresh.uiNumerator) /
                    static_cast<double>(ti.rateRefresh.uiDenominator);
        if (hz >= 30.0 && hz <= 500.0) {
            return hz;
        }
    }
    return 0.0;
}

inline double GetMonitorRefreshRateHz(HWND hwnd = nullptr) noexcept {
    HMONITOR mon = (hwnd && ::IsWindow(hwnd))
        ? ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
        : ::MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);

    double monHz = 0.0;
    if (mon) {
        MONITORINFOEXW mi = {};
        mi.cbSize = sizeof(mi);
        if (::GetMonitorInfoW(mon, &mi)) {
            DEVMODEW dm = {};
            dm.dmSize = sizeof(dm);
            if (::EnumDisplaySettingsExW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm, 0) &&
                dm.dmDisplayFrequency >= 30 && dm.dmDisplayFrequency <= 500) {
                monHz = static_cast<double>(dm.dmDisplayFrequency);
            }
        }
    }

    double dwmHz = GetDwmRefreshRateHz();
    if (monHz > 0.0 && dwmHz > 0.0) {
        // Use exact fractional DWM refresh rate when on the same Hz class (e.g. 143.998 / 59.94 Hz),
        // or the window's own monitor Hz on mixed-Hz multi-monitor setups.
        return (std::fabs(dwmHz - monHz) < 2.0) ? dwmHz : monHz;
    }
    if (monHz > 0.0) return std::clamp(monHz, 30.0, 500.0);
    if (dwmHz > 0.0) return std::clamp(dwmHz, 30.0, 500.0);
    return 60.0;
}

class FramePacer {
public:
    FramePacer() noexcept {
        ::QueryPerformanceFrequency(&freq_);
        ::QueryPerformanceCounter(&lastQpc_);
        HANDLE h = ::CreateWaitableTimerExW(
            nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!h) {
            h = ::CreateWaitableTimerW(nullptr, TRUE, nullptr);
        }
        waitTimer_.Reset(h);
    }

    FramePacer(const FramePacer&) = delete;
    FramePacer& operator=(const FramePacer&) = delete;

    void Reset() noexcept {
        active_ = false;
    }

    // Locks frame delivery to the display's exact VBlank refresh rate (60/120/144/165/240/360 Hz).
    // Returns real elapsed dtSec clamped safely for animation integration.
    float WaitNextFrame(HWND hwnd = nullptr) noexcept {
        LARGE_INTEGER now = {};
        ::QueryPerformanceCounter(&now);

        HMONITOR curMon = (hwnd && ::IsWindow(hwnd))
            ? ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
            : ::MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);

        bool needQuery = !rateCached_ || (curMon != cachedMon_);
        if (!needQuery && freq_.QuadPart > 0) {
            double sinceQuery = static_cast<double>(now.QuadPart - lastRateQueryQpc_.QuadPart) /
                                static_cast<double>(freq_.QuadPart);
            if (sinceQuery >= 0.5) needQuery = true;
        }
        if (needQuery) {
            cachedMon_ = curMon;
            cachedMonHz_ = GetMonitorRefreshRateHz(hwnd);
            cachedDwmHz_ = GetDwmRefreshRateHz();
            lastRateQueryQpc_ = now;
            rateCached_ = true;
        }

        double monHz = cachedMonHz_;
        double dwmHz = cachedDwmHz_;
        double targetSec = 1.0 / monHz;

        if (!active_ || freq_.QuadPart <= 0) {
            lastQpc_ = now;
            active_ = true;
            return static_cast<float>(std::clamp(targetSec, 0.001, 0.05));
        }

        auto elapsedSinceLast = [this](LARGE_INTEGER t) noexcept -> double {
            return static_cast<double>(t.QuadPart - lastQpc_.QuadPart) /
                   static_cast<double>(freq_.QuadPart);
        };

        // Use DwmFlush() whenever DWM's composition rate covers this monitor's refresh rate
        // (true hardware VSync). Only bypass DwmFlush on mixed-Hz setups where the target window
        // sits on a higher-Hz secondary monitor than the primary DWM clock.
        bool useDwmFlush = (dwmHz <= 0.0) || (monHz <= dwmHz + 2.0);
        if (useDwmFlush) {
            HRESULT hr = ::DwmFlush();
            ::QueryPerformanceCounter(&now);
            double dt = elapsedSinceLast(now);
            if (FAILED(hr) || dt < targetSec * 0.45) {
                WaitRemaining(targetSec - dt);
                ::QueryPerformanceCounter(&now);
            }
        } else {
            double dt = elapsedSinceLast(now);
            if (dt < targetSec * 0.92) {
                WaitRemaining(targetSec - dt);
                ::QueryPerformanceCounter(&now);
            }
        }

        double finalDt = elapsedSinceLast(now);
        lastQpc_ = now;
        return static_cast<float>(std::clamp(finalDt, 0.0005, 0.05));
    }

private:
    void WaitRemaining(double sec) noexcept {
        if (sec <= 0.0003) return;
        if (waitTimer_.Valid()) {
            LARGE_INTEGER due = {};
            due.QuadPart = -static_cast<LONGLONG>(sec * 10000000.0); // relative 100ns units
            if (::SetWaitableTimer(waitTimer_.Get(), &due, 0, nullptr, nullptr, FALSE)) {
                ::WaitForSingleObject(waitTimer_.Get(), 50);
                return;
            }
        }
        DWORD ms = static_cast<DWORD>(std::max(1.0, std::floor(sec * 1000.0)));
        ::Sleep(ms);
    }

    LARGE_INTEGER freq_ = {};
    LARGE_INTEGER lastQpc_ = {};
    LARGE_INTEGER lastRateQueryQpc_ = {};
    UniqueHandle waitTimer_;
    HMONITOR cachedMon_ = nullptr;
    double cachedMonHz_ = 60.0;
    double cachedDwmHz_ = 0.0;
    bool rateCached_ = false;
    bool active_ = false;
};

inline uint32_t LerpArgb(uint32_t c0, uint32_t c1, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    auto mix = [t](uint32_t shift, uint32_t a, uint32_t b) noexcept -> uint8_t {
        float va = static_cast<float>((a >> shift) & 0xFFu);
        float vb = static_cast<float>((b >> shift) & 0xFFu);
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(va + (vb - va) * t)), 0, 255));
    };
    return MakeArgb(mix(24, c0, c1), mix(16, c0, c1), mix(8, c0, c1), mix(0, c0, c1));
}

inline D2D1_COLOR_F ArgbToD2D(uint32_t argb, float alphaMul = 1.0f) noexcept {
    float a = static_cast<float>((argb >> 24) & 0xFF) / 255.0f * alphaMul;
    float r = static_cast<float>((argb >> 16) & 0xFF) / 255.0f;
    float g = static_cast<float>((argb >> 8) & 0xFF) / 255.0f;
    float b = static_cast<float>(argb & 0xFF) / 255.0f;
    return D2D1::ColorF(r, g, b, std::clamp(a, 0.0f, 1.0f));
}

inline COLORREF ArgbToColorRef(uint32_t argb) noexcept {
    return RGB((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF);
}

inline bool ParseHexColor(std::string_view hex, uint32_t& outArgb) noexcept {
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    if (hex.size() != 6 && hex.size() != 8) return false;
    uint32_t val = 0;
    for (char c : hex) {
        val <<= 4;
        if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(10 + (c - 'a'));
        else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(10 + (c - 'A'));
        else return false;
    }
    outArgb = (hex.size() == 6) ? (0xFF000000u | val) : val;
    return true;
}

inline std::string FormatHexColor(uint32_t argb, bool includeAlpha = false) {
    char buf[16] = {};
    if (includeAlpha) {
        std::snprintf(buf, sizeof(buf), "#%08X", argb);
    } else {
        std::snprintf(buf, sizeof(buf), "#%06X", argb & 0x00FFFFFFu);
    }
    return std::string(buf);
}

struct HsvColor {
    float h = 0.0f; // [0, 360)
    float s = 0.0f; // [0, 1]
    float v = 0.0f; // [0, 1]
};

inline HsvColor ArgbToHsv(uint32_t argb) noexcept {
    float r = static_cast<float>((argb >> 16) & 0xFF) / 255.0f;
    float g = static_cast<float>((argb >> 8) & 0xFF) / 255.0f;
    float b = static_cast<float>(argb & 0xFF) / 255.0f;
    float mx = std::max({r, g, b});
    float mn = std::min({r, g, b});
    float d = mx - mn;

    HsvColor out;
    out.v = mx;
    out.s = (mx > 1e-6f) ? (d / mx) : 0.0f;
    if (d <= 1e-6f) {
        out.h = 0.0f;
    } else if (mx == r) {
        out.h = 60.0f * std::fmod(((g - b) / d), 6.0f);
        if (out.h < 0.0f) out.h += 360.0f;
    } else if (mx == g) {
        out.h = 60.0f * (((b - r) / d) + 2.0f);
    } else {
        out.h = 60.0f * (((r - g) / d) + 4.0f);
    }
    return out;
}

inline uint32_t HsvToArgb(float h, float s, float v, uint8_t alpha = 255) noexcept {
    h = std::fmod(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    s = std::clamp(s, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);

    float c = v * s;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0, g = 0, b = 0;

    if (h < 60.0f)       { r = c; g = x; b = 0; }
    else if (h < 120.0f) { r = x; g = c; b = 0; }
    else if (h < 180.0f) { r = 0; g = c; b = x; }
    else if (h < 240.0f) { r = 0; g = x; b = c; }
    else if (h < 300.0f) { r = x; g = 0; b = c; }
    else                 { r = c; g = 0; b = x; }

    auto toByte = [](float f) noexcept -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(f * 255.0f)), 0, 255));
    };
    return MakeArgb(alpha, toByte(r + m), toByte(g + m), toByte(b + m));
}

// ============================================================================
// Filesystem & Atomic Persistence Helpers
// ============================================================================

inline std::wstring GetLocalAppDataVeilDir() {
    wchar_t path[MAX_PATH] = {};
    if (SUCCEEDED(::SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, path))) {
        std::wstring dir(path);
        if (!dir.empty() && dir.back() != L'\\') dir.push_back(L'\\');
        dir += L"VEIL";
        return dir;
    }
    return L".";
}

inline bool EnsureDirectoryExists(const std::wstring& dir) {
    if (dir.empty()) return false;
    DWORD attr = ::GetFileAttributesW(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        return true;
    }
    // Create parent recursively if needed
    size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos > 2) {
        EnsureDirectoryExists(dir.substr(0, pos));
    }
    if (::CreateDirectoryW(dir.c_str(), nullptr)) return true;
    return ::GetLastError() == ERROR_ALREADY_EXISTS;
}

inline bool ReadFileUtf8(const std::wstring& path, std::string& outData) {
    outData.clear();
    UniqueHandle h(::CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h.Valid()) return false;

    LARGE_INTEGER sz = {};
    if (!::GetFileSizeEx(h.Get(), &sz) || sz.QuadPart < 0 || sz.QuadPart > 16 * 1024 * 1024) {
        return false;
    }
    outData.resize(static_cast<size_t>(sz.QuadPart));
    if (sz.QuadPart == 0) return true;

    DWORD totalRead = 0;
    DWORD target = static_cast<DWORD>(sz.QuadPart);
    while (totalRead < target) {
        DWORD chunk = 0;
        if (!::ReadFile(h.Get(), outData.data() + totalRead, target - totalRead, &chunk, nullptr) || chunk == 0) {
            outData.clear();
            return false;
        }
        totalRead += chunk;
    }
    // Strip UTF-8 BOM if present
    if (outData.size() >= 3 &&
        static_cast<uint8_t>(outData[0]) == 0xEF &&
        static_cast<uint8_t>(outData[1]) == 0xBB &&
        static_cast<uint8_t>(outData[2]) == 0xBF) {
        outData.erase(0, 3);
    }
    return true;
}

inline bool WriteFileAtomicUtf8(const std::wstring& path, const std::string& data) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirectoryExists(path.substr(0, slash));
    }
    std::wstring tmpPath = path + L".tmp";
    {
        UniqueHandle h(::CreateFileW(
            tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!h.Valid()) return false;

        DWORD totalWritten = 0;
        DWORD target = static_cast<DWORD>(data.size());
        while (totalWritten < target) {
            DWORD chunk = 0;
            if (!::WriteFile(h.Get(), data.data() + totalWritten, target - totalWritten, &chunk, nullptr)) {
                return false;
            }
            totalWritten += chunk;
        }
        ::FlushFileBuffers(h.Get());
    }
    if (!::MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ::DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

} // namespace veil
