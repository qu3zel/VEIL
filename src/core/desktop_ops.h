#pragma once

#include "core/common.h"
#include "core/manifest.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace veil {

// ============================================================================
// Multi-Monitor & Virtual Screen Geometry
// ============================================================================

struct MonitorInfo {
    HMONITOR hMonitor = nullptr;
    RECT bounds = {};
    RECT workArea = {};
    UINT dpi = 96;
    bool isPrimary = false;
};

std::vector<MonitorInfo> EnumerateMonitors();
RECT GetVirtualScreenRect();

RECT ClampRectToBounds(RECT rc, const RECT& bounds, int minWidth = 80, int minHeight = 60) noexcept;
RECT ClampRectToVirtualScreen(RECT rc, int minWidth = 80, int minHeight = 60);
RECT ClampRectToNearestMonitor(RECT rc, bool useWorkArea = false, int minWidth = 80, int minHeight = 60);

// ============================================================================
// Safe Desktop Icon Hide / Restore & Crash Recovery
// ============================================================================

HWND FindDesktopListView();
bool AreDesktopIconsVisible();

// Persists desktop_icons_hidden immediately when hiding, clears it on restore.
bool SetDesktopIconsHidden(bool hide, VeilConfig& cfg, const std::wstring& configPath = {});

// Restores icons if a previous session exited abnormally with desktop_icons_hidden == true.
bool RecoverDesktopIconsIfNeeded(VeilConfig& cfg, const std::wstring& configPath = {});

// Installs console Ctrl+C / close handler for emergency cleanup.
void InstallEmergencyCleanupHandler(std::function<void()> callback);
void UninstallEmergencyCleanupHandler();

// ============================================================================
// Global Hotkey Parsing & Registration
// ============================================================================

enum class HotkeyId : int {
    PanicToggle = 1,
    RegionSnip = 2,
    WindowPicker = 3,
    PeekHold = 4,
    DesktopIconsToggle = 5
};

struct HotkeySpec {
    UINT modifiers = 0; // MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN
    UINT vk = 0;
    bool valid = false;
};

bool ParseHotkeyString(std::string_view text, HotkeySpec& out);
std::string FormatHotkeyString(const HotkeySpec& spec);
bool IsHotkeyHeldAsync(const HotkeySpec& spec) noexcept;

struct HotkeyRegStatus {
    HotkeyId id = HotkeyId::PanicToggle;
    HotkeySpec spec;
    bool registered = false;
    bool conflict = false;
};

class HotkeyManager {
public:
    HotkeyManager() = default;
    ~HotkeyManager();

    HotkeyManager(const HotkeyManager&) = delete;
    HotkeyManager& operator=(const HotkeyManager&) = delete;

    void AttachWindow(HWND hwnd) noexcept { hwnd_ = hwnd; }
    void ApplyConfig(const HotkeyConfig& cfg);
    void UnregisterAll();

    bool IsRegistered(HotkeyId id) const noexcept;
    bool HasConflict(HotkeyId id) const noexcept;
    HotkeySpec GetSpec(HotkeyId id) const noexcept;

private:
    void RegisterOne(HotkeyId id, std::string_view text);

    HWND hwnd_ = nullptr;
    HotkeyRegStatus slots_[5] = {};
};

} // namespace veil
