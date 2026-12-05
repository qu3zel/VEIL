#pragma once

#include "core/common.h"
#include "core/i18n.h"
#include "core/manifest.h"

#include <functional>
#include <string>

namespace veil {

struct TrayCallbacks {
    std::function<void()> onOpenStudio;
    std::function<void()> onTogglePanic;
    std::function<void()> onStartRegionSnip;
    std::function<void()> onStartWindowPicker;
    std::function<void()> onTogglePresentation;
    std::function<void()> onToggleFloatingPill;
    std::function<void(const std::string& profileId)> onSelectProfile;
    std::function<void()> onQuit;
};

class TrayIcon {
public:
    TrayIcon() = default;
    ~TrayIcon() { Remove(); }

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool Create(HWND ownerHwnd, HINSTANCE hInst, TrayCallbacks callbacks);
    void Remove();
    void RecreateAfterExplorerRestart();

    void UpdateTooltip(const std::wstring& tip);
    void HandleTrayMessage(
        LPARAM lParam,
        Lang lang,
        const VeilConfig& cfg,
        bool panicActive,
        bool desktopIconsHidden);

private:
    void ShowContextMenu(Lang lang, const VeilConfig& cfg, bool panicActive, bool desktopIconsHidden);

    HWND ownerHwnd_ = nullptr;
    HINSTANCE hInst_ = nullptr;
    UniqueIcon icon_;
    bool installed_ = false;
    std::wstring lastTip_ = L"VEIL";
    TrayCallbacks cb_;
};

} // namespace veil
