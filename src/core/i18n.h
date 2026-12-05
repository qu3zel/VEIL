#pragma once

#include "core/common.h"

#include <string_view>

namespace veil {

enum class Lang { TR = 0, EN = 1 };

inline Lang ResolveLanguage(std::string_view pref) noexcept {
    if (pref == "tr" || pref == "TR") return Lang::TR;
    if (pref == "en" || pref == "EN") return Lang::EN;
    LANGID lid = ::GetUserDefaultUILanguage();
    return (PRIMARYLANGID(lid) == LANG_TURKISH) ? Lang::TR : Lang::EN;
}

enum class StrId {
    AppSubtitle = 0,
    LangAuto,
    LangTr,
    LangEn,

    // Navigation Tabs
    TabLiveShields,
    TabRulesProfiles,
    TabAppearance,
    TabShortcutsPres,

    // Live Shields Tab
    QuickActionsTitle,
    BtnPickWindow,
    BtnDrawRegion,
    BtnPanicVeil,
    BtnPanicActive,
    BtnClearAll,
    OpenWindowsTitle,
    BtnRefresh,
    ActiveRegionsTitle,
    NoOpenWindows,
    NoActiveRegions,
    StatusShielded,
    BtnShield,
    BtnUnshield,
    BtnClickThrough,
    BtnInteractive,
    BtnStyleNext,
    BtnDelete,

    // Auto Rules & Profiles Tab
    ProfilesTitle,
    AutoRulesTitle,
    BtnAddRule,
    BtnEdit,
    AutoApplyToggle,
    NoRulesYet,
    RuleModalTitle,
    RuleNameLabel,
    RuleProcessLabel,
    RuleTitleLabel,
    RuleEnabledLabel,
    RuleStyleLabel,
    RuleStyleDefault,
    RuleValidationError,
    ConfirmDeleteRuleTitle,
    ConfirmDeleteRuleBody,

    // Appearance Tab
    StylesTitle,
    StyleFrosted,
    StyleObsidian,
    StyleHatch,
    StyleMinimal,
    LivePreviewTitle,
    OpacityLabel,
    CornerRadiusLabel,
    PrimaryColorLabel,
    AccentColorLabel,
    CustomLabelTitle,
    ShowBadgeToggle,
    BtnPickColor,

    // Shortcuts & Presentation Mode Tab
    HotkeysTitle,
    HkPanic,
    HkRegionSnip,
    HkWindowPicker,
    HkPeekHold,
    HkDesktopIcons,
    HkPressKeys,
    HkConflict,
    BtnResetHotkeys,
    PresentationTitle,
    ToggleHideDesktopIcons,
    DesktopRecoveryNote,
    ToggleFloatingPill,
    ToggleExcludeCapture,
    ToggleStartMinimized,

    // Overlays
    OverlayDefaultBadge,
    OverlayClickThroughBadge,
    OverlayPeekHint,
    PanicTitle,
    PanicSubtitle,
    RegionSnipHint,
    WindowPickerHint,

    // Floating Pill & Tray
    PillPanic,
    PillPresent,
    PillRegion,
    PillPick,
    TrayOpenStudio,
    TrayPanic,
    TrayRegionSnip,
    TrayWindowPick,
    TrayPresentation,
    TrayFloatingPill,
    TrayProfiles,
    TrayExit,

    // Dialogs
    BtnOk,
    BtnCancel,
    BtnSave,
    BtnYes,
    BtnNo,
    ColorPickerTitle,

    // Spotlight Tour
    TourStep1Title,
    TourStep1Body,
    TourStep2Title,
    TourStep2Body,
    TourStep3Title,
    TourStep3Body,
    TourStep4Title,
    TourStep4Body,
    TourStep5Title,
    TourStep5Body,
    TourNext,
    TourBack,
    TourFinish,
    TourSkip,

    // Status & Recovery
    StatusProtected,
    StatusStealthOn,
    StatusStealthOff,
    RecoveredDesktopNotice,
    RegionDefaultPrefix,

    Count
};

inline const wchar_t* Tr(Lang lang, StrId id) noexcept {
    struct Entry {
        const wchar_t* tr;
        const wchar_t* en;
    };

    static constexpr Entry kTable[static_cast<size_t>(StrId::Count)] = {
        {L"Canlı Ekran Gizlilik Perdesi", L"Live Screen Privacy Veil"},
        {L"OTO", L"AUTO"},
        {L"TR", L"TR"},
        {L"EN", L"EN"},

        // Tabs
        {L"Canlı Kalkanlar", L"Live Shields"},
        {L"Kurallar & Profiller", L"Rules & Profiles"},
        {L"Perde Görünümü", L"Veil Appearance"},
        {L"Kısayollar & Sunum", L"Shortcuts & Present"},

        // Live Shields
        {L"Hızlı Gizlilik Aksiyonları", L"Quick Privacy Actions"},
        {L"Pencere Seç", L"Pick Window"},
        {L"Bölge Çiz", L"Draw Region"},
        {L"Panik Perdesi", L"Panic Veil"},
        {L"Panik Aktif", L"Panic Active"},
        {L"Tümünü Kaldır", L"Clear All"},
        {L"Açık Pencereler", L"Open Windows"},
        {L"Yenile", L"Refresh"},
        {L"Aktif Bölge Perdeleri", L"Active Region Veils"},
        {L"Takip edilebilir açık pencere bulunamadı.", L"No eligible open windows found."},
        {L"Henüz bölge perdesi yok. \"Bölge Çiz\" ile ekleyin.", L"No region veils yet. Click \"Draw Region\" to add one."},
        {L"KALKANLI", L"SHIELDED"},
        {L"Kalkanla", L"Shield"},
        {L"Kaldır", L"Unshield"},
        {L"Tıklama Geçirir", L"Click-Through"},
        {L"Etkileşimli", L"Interactive"},
        {L"Stil", L"Style"},
        {L"Sil", L"Delete"},

        // Auto Rules & Profiles
        {L"Hazır Yayın Profilleri", L"Streaming & Work Profiles"},
        {L"Otomatik Kalkan Kuralları", L"Automatic Shield Rules"},
        {L"+ Yeni Kural", L"+ Add Rule"},
        {L"Düzenle", L"Edit"},
        {L"Otomatik kuralları anlık uygula", L"Auto-apply rules in real time"},
        {L"Bu profilde kural yok. Yeni kural ekleyin.", L"No rules in this profile. Add a new rule."},
        {L"Otomatik Kural Düzenleyici", L"Auto-Rule Editor"},
        {L"Kural Adı", L"Rule Name"},
        {L"Süreç Eşleşmesi (ör. Discord.exe, *pass*)", L"Process Match (e.g. Discord.exe, *pass*)"},
        {L"Pencere Başlığı (ör. *.env*, *Gizli*)", L"Window Title (e.g. *.env*, *Secret*)"},
        {L"Kural Etkin", L"Rule Enabled"},
        {L"Kural Perde Stili", L"Rule Veil Style"},
        {L"Profil Varsayılanı", L"Profile Default"},
        {L"En az bir süreç veya pencere başlığı deseni girin.", L"Enter at least one process or window title pattern."},
        {L"Kuralı Sil", L"Delete Rule"},
        {L"Seçili otomatik kural kalıcı olarak silinsin mi?", L"Permanently delete the selected automatic rule?"},

        // Appearance
        {L"Perde Stili Seçimi", L"Veil Style"},
        {L"Buzlu Cam (Acrylic)", L"Frosted / Acrylic"},
        {L"Obsidyen Perde", L"Obsidian Veil"},
        {L"Çapraz Tarama Izgara", L"Diagonal Hatch Grid"},
        {L"Minimal Düz", L"Minimal Solid"},
        {L"Canlı Perde Önizlemesi", L"Live Veil Preview"},
        {L"Opaklık", L"Opacity"},
        {L"Köşe Yarıçapı", L"Corner Radius"},
        {L"Ana Perde Rengi", L"Primary Veil Color"},
        {L"Vurgu Rengi", L"Accent Color"},
        {L"Özel Perde Etiketi (boş = varsayılan)", L"Custom Veil Label (empty = default)"},
        {L"Kalkan rozeti ve etiketini göster", L"Show shield badge and label"},
        {L"Renk Seç", L"Pick Color"},

        // Shortcuts & Presentation
        {L"Global Kısayollar (5)", L"Global Hotkeys (5)"},
        {L"Panik Perdesi Aç/Kapat", L"Toggle Panic Veil"},
        {L"Ekrandan Bölge Çiz", L"Draw Region Snip"},
        {L"Crosshair Pencere Seçici", L"Crosshair Window Picker"},
        {L"Göz At (Basılı Tut — Peek)", L"Hold to Peek"},
        {L"Masaüstü İkonlarını Gizle/Göster", L"Toggle Desktop Icons"},
        {L"Tuş kombinasyonuna basın...", L"Press key combination..."},
        {L"Çakışma", L"Conflict"},
        {L"Varsayılanlara Sıfırla", L"Reset Defaults"},
        {L"Sunum Modu & Yakalama Gizliliği", L"Presentation Mode & Capture Stealth"},
        {L"Masaüstü ikonlarını gizle (Sunum Modu)", L"Hide desktop icons (Presentation Mode)"},
        {L"Çıkışta veya beklenmedik kapanmada ikonlar otomatik kurtarılır.", L"Icons are automatically restored on exit or crash recovery."},
        {L"Yüzen Kontrol Hapı'nı (Floating Pill) göster", L"Show Floating Control Pill"},
        {L"VEIL arayüzünü yakalamadan gizle (WDA_EXCLUDEFROMCAPTURE)", L"Hide VEIL UI from screen capture (WDA_EXCLUDEFROMCAPTURE)"},
        {L"Sistem tepsisinde küçültülmüş başlat", L"Start minimized in system tray"},

        // Overlays
        {L"VEIL İLE KORUNUYOR", L"PROTECTED BY VEIL"},
        {L"TIKLAMA GEÇİRİR", L"CLICK-THROUGH"},
        {L"Göz atmak için kısayolu basılı tutun", L"Hold Peek hotkey to preview"},
        {L"EKRAN GİZLİLİK PERDESİ AKTİF", L"PRIVACY PANIC VEIL ACTIVE"},
        {L"Devam etmek için Panik kısayoluna veya ESC tuşuna basın", L"Press Panic hotkey or ESC to resume"},
        {L"Gizlenecek bölgeyi sürükleyip çizin  •  ESC / Sağ tık: İptal", L"Drag to draw a privacy region  •  ESC / Right-click: Cancel"},
        {L"Kalkanlamak istediğiniz pencereye tıklayın  •  ESC / Sağ tık: İptal", L"Click any window to shield it  •  ESC / Right-click: Cancel"},

        // Floating Pill & Tray
        {L"PANİK", L"PANIC"},
        {L"SUNUM", L"PRESENT"},
        {L"BÖLGE", L"REGION"},
        {L"SEÇ", L"PICK"},
        {L"VEIL Stüdyoyu Aç", L"Open VEIL Studio"},
        {L"Panik Perdesi Aç/Kapat", L"Toggle Panic Veil"},
        {L"Bölge Perdesi Çiz", L"Draw Region Veil"},
        {L"Pencere Kalkanı Seç", L"Pick Window Shield"},
        {L"Sunum Modu (Masaüstü İkonları)", L"Presentation Mode (Desktop Icons)"},
        {L"Yüzen Kontrol Hapı", L"Floating Control Pill"},
        {L"Profiller", L"Profiles"},
        {L"VEIL'den Çık", L"Quit VEIL"},

        // Dialogs
        {L"Tamam", L"OK"},
        {L"İptal", L"Cancel"},
        {L"Kaydet", L"Save"},
        {L"Evet", L"Yes"},
        {L"Hayır", L"No"},
        {L"VEIL HSV Renk Seçici", L"VEIL HSV Color Picker"},

        // Spotlight Tour
        {L"Dil, Ölçek ve Rehber", L"Language, Scale & Guide"},
        {L"Üst çubuktan OTO/TR/EN dilini ve %80–%130 arayüz ölçeğini (Ctrl + +/-/0) anında ayarlayabilir, ? ile bu turu tekrar açabilirsiniz.",
         L"Switch AUTO/TR/EN language and 80%–130% UI scale (Ctrl + +/-/0) from the top bar, or reopen this tour anytime via ?."},
        {L"Canlı Kalkanlar ve Hızlı Araçlar", L"Live Shields & Quick Tools"},
        {L"Crosshair ile tek tıkla pencere kalkanlayın, ekrandan sabit bölge perdesi çizin veya Panik Perdesi ile tüm monitörleri anında kapatın.",
         L"Lock a shield onto any window with Crosshair, draw fixed region veils, or cover every monitor instantly with Panic Veil."},
        {L"Profiller ve Otomatik Kurallar", L"Profiles & Auto-Rules"},
        {L"Kodlama, Toplantı ve OBS profilleri arasında geçin; süreç adı veya başlık kurallarıyla hassas pencereleri otomatik gizleyin.",
         L"Switch between Coding, Meeting, and OBS profiles; automatically shield sensitive apps by process name or title rules."},
        {L"4 Perde Stili ve Canlı Önizleme", L"4 Veil Styles & Live Preview"},
        {L"Buzlu Cam, Obsidyen, Çapraz Tarama veya Minimal Düz stilini seçin; opaklık, köşe yarıçapı ve HSV renklerini canlı görün.",
         L"Choose Frosted, Obsidian, Diagonal Hatch, or Minimal Solid; tune opacity, corner radius, and HSV colors live."},
        {L"Yakalama Gizliliği & Yüzen Hap", L"Capture Stealth & Floating Pill"},
        {L"VEIL Stüdyo ve Yüzen Hap WDA_EXCLUDEFROMCAPTURE ile yayında görünmezken, kalkanlarınız OBS/Discord yayınında tam görünür kalır.",
         L"VEIL Studio and Floating Pill stay invisible on OBS/Discord via WDA_EXCLUDEFROMCAPTURE while your privacy veils remain visible."},
        {L"İleri →", L"Next →"},
        {L"← Geri", L"← Back"},
        {L"Başla", L"Get Started"},
        {L"Atla", L"Skip"},

        // Status
        {L"kalkan aktif", L"active shields"},
        {L"Yakalama Gizli", L"Capture Stealth ON"},
        {L"Yakalama Görünür", L"Capture Visible"},
        {L"Önceki oturumdan gizli kalan masaüstü ikonları güvenle geri getirildi.", L"Desktop icons hidden in a previous session were safely restored."},
        {L"Bölge", L"Region"}
    };

    size_t idx = static_cast<size_t>(id);
    if (idx >= static_cast<size_t>(StrId::Count)) return L"";
    return (lang == Lang::TR) ? kTable[idx].tr : kTable[idx].en;
}

} // namespace veil
