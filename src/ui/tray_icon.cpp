#include "ui/tray_icon.h"

namespace veil {

namespace {

constexpr UINT kTrayUid = 4001;
constexpr UINT kCmdOpenStudio    = 5001;
constexpr UINT kCmdTogglePanic   = 5002;
constexpr UINT kCmdRegionSnip    = 5003;
constexpr UINT kCmdWindowPicker  = 5004;
constexpr UINT kCmdPresentation  = 5005;
constexpr UINT kCmdFloatingPill  = 5006;
constexpr UINT kCmdQuit          = 5009;
constexpr UINT kCmdProfileBase   = 5100;

} // namespace

bool TrayIcon::Create(HWND ownerHwnd, HINSTANCE hInst, TrayCallbacks callbacks) {
    Remove();
    ownerHwnd_ = ownerHwnd;
    hInst_ = hInst;
    cb_ = std::move(callbacks);

    int cx = ::GetSystemMetrics(SM_CXSMICON);
    int cy = ::GetSystemMetrics(SM_CYSMICON);
    HICON loaded = static_cast<HICON>(::LoadImageW(
        hInst_, MAKEINTRESOURCEW(kIconResId), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR));
    if (!loaded) {
        loaded = ::LoadIconW(nullptr, IDI_SHIELD);
    }
    icon_.Reset(loaded);

    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = ownerHwnd_;
    nid.uID = kTrayUid;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kWmTrayIcon;
    nid.hIcon = icon_.Get();
    std::wcsncpy(nid.szTip, lastTip_.c_str(), 127);

    installed_ = ::Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    return installed_;
}

void TrayIcon::Remove() {
    if (installed_ && ownerHwnd_) {
        NOTIFYICONDATAW nid = {};
        nid.cbSize = sizeof(nid);
        nid.hWnd = ownerHwnd_;
        nid.uID = kTrayUid;
        ::Shell_NotifyIconW(NIM_DELETE, &nid);
    }
    installed_ = false;
    icon_.Reset();
}

void TrayIcon::RecreateAfterExplorerRestart() {
    if (!ownerHwnd_ || !hInst_) return;
    installed_ = false;
    Create(ownerHwnd_, hInst_, cb_);
}

void TrayIcon::UpdateTooltip(const std::wstring& tip) {
    lastTip_ = tip;
    if (!installed_ || !ownerHwnd_) return;
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = ownerHwnd_;
    nid.uID = kTrayUid;
    nid.uFlags = NIF_TIP;
    std::wcsncpy(nid.szTip, lastTip_.c_str(), 127);
    ::Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayIcon::HandleTrayMessage(
    LPARAM lParam,
    Lang lang,
    const VeilConfig& cfg,
    bool panicActive,
    bool desktopIconsHidden) {
    UINT evt = LOWORD(static_cast<DWORD>(lParam));
    if (evt == WM_LBUTTONDBLCLK) {
        if (cb_.onOpenStudio) cb_.onOpenStudio();
    } else if (evt == WM_RBUTTONUP || evt == WM_CONTEXTMENU) {
        ShowContextMenu(lang, cfg, panicActive, desktopIconsHidden);
    }
}

void TrayIcon::ShowContextMenu(Lang lang, const VeilConfig& cfg, bool panicActive, bool desktopIconsHidden) {
    if (!ownerHwnd_) return;
    HMENU menu = ::CreatePopupMenu();
    if (!menu) return;

    ::AppendMenuW(menu, MF_STRING, kCmdOpenStudio, Tr(lang, StrId::TrayOpenStudio));
    ::SetMenuDefaultItem(menu, kCmdOpenStudio, FALSE);
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    ::AppendMenuW(menu, MF_STRING | (panicActive ? MF_CHECKED : 0),
                  kCmdTogglePanic, Tr(lang, StrId::TrayPanic));
    ::AppendMenuW(menu, MF_STRING, kCmdRegionSnip, Tr(lang, StrId::TrayRegionSnip));
    ::AppendMenuW(menu, MF_STRING, kCmdWindowPicker, Tr(lang, StrId::TrayWindowPick));
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    ::AppendMenuW(menu, MF_STRING | (desktopIconsHidden ? MF_CHECKED : 0),
                  kCmdPresentation, Tr(lang, StrId::TrayPresentation));
    ::AppendMenuW(menu, MF_STRING | (cfg.floatingPillVisible ? MF_CHECKED : 0),
                  kCmdFloatingPill, Tr(lang, StrId::TrayFloatingPill));

    HMENU profSub = ::CreatePopupMenu();
    if (profSub) {
        for (size_t i = 0; i < cfg.profiles.size() && i < 20; ++i) {
            const auto& p = cfg.profiles[i];
            std::wstring pName = Utf8ToWide(p.name);
            bool active = (p.id == cfg.activeProfileId);
            ::AppendMenuW(profSub, MF_STRING | (active ? MF_CHECKED : 0),
                          kCmdProfileBase + static_cast<UINT>(i), pName.c_str());
        }
        ::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(profSub), Tr(lang, StrId::TrayProfiles));
    }

    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdQuit, Tr(lang, StrId::TrayExit));

    POINT pt = {};
    ::GetCursorPos(&pt);
    ::SetForegroundWindow(ownerHwnd_);
    UINT cmd = static_cast<UINT>(::TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        pt.x, pt.y, 0, ownerHwnd_, nullptr));
    ::PostMessageW(ownerHwnd_, WM_NULL, 0, 0);
    ::DestroyMenu(menu);

    if (cmd == kCmdOpenStudio && cb_.onOpenStudio)                 cb_.onOpenStudio();
    else if (cmd == kCmdTogglePanic && cb_.onTogglePanic)          cb_.onTogglePanic();
    else if (cmd == kCmdRegionSnip && cb_.onStartRegionSnip)       cb_.onStartRegionSnip();
    else if (cmd == kCmdWindowPicker && cb_.onStartWindowPicker)   cb_.onStartWindowPicker();
    else if (cmd == kCmdPresentation && cb_.onTogglePresentation)  cb_.onTogglePresentation();
    else if (cmd == kCmdFloatingPill && cb_.onToggleFloatingPill)  cb_.onToggleFloatingPill();
    else if (cmd == kCmdQuit && cb_.onQuit)                        cb_.onQuit();
    else if (cmd >= kCmdProfileBase && cmd < kCmdProfileBase + cfg.profiles.size()) {
        if (cb_.onSelectProfile) {
            cb_.onSelectProfile(cfg.profiles[cmd - kCmdProfileBase].id);
        }
    }
}

} // namespace veil
