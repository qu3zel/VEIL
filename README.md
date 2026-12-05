# VEIL — Native Windows Live Screen Share & Privacy Veil

<p align="center">
  <img src="docs/preview.png" alt="VEIL Studio Classic Modern Preview" width="960">
</p>

**VEIL**, canlı ekran paylaşımı (Discord, OBS, Zoom, Teams), yayın ve sunumlar sırasında hassas pencereleri, özel ekran bölgelerini veya tüm monitörleri anında gizleyen **sıfır dış bağımlılıklı, tek taşınabilir `.exe` (~680 KB)** Windows gizlilik perdesi aracıdır.

Saf **C++17 + Win32 + Direct2D + DirectWrite + WIC + DWM** ile geliştirilmiştir — Electron, WebView2, Qt, .NET veya harici çalışma zamanı DLL'i gerektirmez.

---

## Öne Çıkan Özellikler

- **Yakalama Gizliliği Ayrımı (`WDA_EXCLUDEFROMCAPTURE` / `WDA_NONE`):**
  - VEIL Stüdyo, Yüzen Kontrol Hapı (Floating Pill), Bölge Çizim seçicisi ve Crosshair pencere seçicisi `WDA_EXCLUDEFROMCAPTURE` ile OBS/Discord/Zoom yayınında **görünmez** kalır.
  - Pencere Kalkanları, Bölge Perdeleri ve Panik Perdesi `WDA_NONE` ile yayında **tam görünür** kalarak gizli içeriği izleyiciye karşı kapatır.
- **4 Direct2D Perde Stili & Canlı Önizleme:**
  - *Buzlu Cam (Frosted / Acrylic)*, *Obsidyen Perde (Obsidian Veil)*, *Çapraz Tarama Izgara (Diagonal Hatch Grid)* ve *Minimal Düz (Minimal Solid)*.
  - Opaklık (`%15–%100`), köşe yarıçapı (`0–32 px`), özel perde etiketi ve yerleşik **Direct2D HSV Renk Seçici** ile canlı özelleştirme.
- **Polling Yapmadan Anlık Pencere Kalkanı (`SetWinEventHook`):**
  - Hedef pencere taşındığında, boyutlandığında, simge durumuna küçültüldüğünde veya kapatıldığında kalkan sıfır CPU taramasıyla anında senkronize olur.
  - Süreç adı (`Discord.exe`, `*bitwarden*`) ve pencere başlığı (`*.env*`, `*Secret*`) kurallarıyla otomatik kalkanlama; **Kodlama**, **Toplantı** ve **OBS / Yayın** profilleri.
- **Bölge Perdeleri, Click-Through, Hold-to-Peek & Çoklu Monitör Panik Perdesi:**
  - Ekrandan dikdörtgen çizerek taşınabilir/boyutlandırılabilir sabit perdeler oluşturun, **Tıklama Geçirir (`WS_EX_TRANSPARENT`)** moduna kilitleyin veya kısayola basılı tutarak (**Peek / Göz At**) altını anlık kontrol edin.
  - Her monitörü kendi DPI'ında kaplayan animasyonlu tam ekran **Panik Perdesi**.
- **Sunum Modu & Masaüstü İkon Kurtarma Güvenliği:**
  - `Progman` / `WorkerW` üzerinden masaüstü ikonlarını güvenle gizler; `desktop_icons_hidden` durum bayrağı, `WM_QUERYENDSESSION` ve `SetConsoleCtrlHandler` sayesinde normal çıkışta veya beklenmedik kapanma sonrası ilk açılışta ikonları otomatik geri getirir.
- **Noir Glass Stüdyo, Monitör Hz VSync Motoru, Spotlight Rehber, Yüzen Hap & Sistem Tepsisi:**
  - Çerçevesiz DWM yuvarlatılmış pencere, monitörün gerçek yenileme hızına (`60–360+ Hz`) `DwmFlush` VSync ile kilitlenen akıcı Direct2D animasyon motoru (boşta `%0` CPU), **OTO | TR | EN** çift dil desteği, **%80–%130** ölçek (`Ctrl + +/-/0`), Per-Monitor V2 DPI, ilk açılışta oval kesimli ve hareketli kesikli oklu (`- - ->`) **Spotlight Rehber Turu**, ekran köşesinde **Floating Pill** ve **Sistem Tepsisi** menüsü.

---

## Varsayılan Global Kısayollar

| Aksiyon | Varsayılan Kısayol |
|---|---|
| Panik Perdesi Aç/Kapat | `Ctrl+Shift+Space` |
| Ekrandan Bölge Perdesi Çiz | `Ctrl+Shift+R` |
| Crosshair Pencere Seçici | `Ctrl+Shift+W` |
| Göz At (Basılı Tut — Peek) | `Ctrl+Shift+V` |
| Masaüstü İkonlarını Gizle/Göster | `Ctrl+Shift+D` |

*(Tüm 5 kısayol **Kısayollar & Sunum** sekmesinden canlı tuş kaydıyla özelleştirilebilir.)*

---

## Komut Satırı Seçenekleri

```powershell
VEIL.exe                         # Normal başlatma (tek örnek mutex)
VEIL.exe --minimized             # Sistem tepsisinde küçültülmüş başlat
VEIL.exe --profile=obs           # Belirli profille başlat (coding / meeting / obs)
VEIL.exe --selftest              # 18 maddelik otomatik doğrulama paketini çalıştır
VEIL.exe --smoke-test            # Canlı GUI, monitör Hz VSync & WDA_EXCLUDEFROMCAPTURE testi
```

Ayar, kural ve profiller `%LOCALAPPDATA%\VEIL\config.json` dosyasında bağımlılıksız UTF-8 JSON biçiminde atomik olarak saklanır.

---

## Derleme (MSVC & MinGW-w64)

### 1. `build.bat` ile hızlı derleme
```cmd
build.bat                :: Otomatik derleyici algılama (MSVC veya MinGW-w64)
build.bat mingw selftest :: MinGW-w64 ile derle ve --selftest çalıştır
build.bat msvc           :: MSVC (cl.exe + rc.exe) ile derle
build.bat clean          :: Derleme çıktılarını temizle
```

### 2. CMake ile derleme
```powershell
cmake -B build_cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build_cmake
```

---

## Sıfır Dış Bağımlılık Doğrulaması

`objdump -p VEIL.exe | Select-String "DLL Name"` çıktısı yalnızca standart Windows sistem DLL'lerini içerir:

```text
d2d1.dll  dwmapi.dll  DWrite.dll  GDI32.dll  KERNEL32.dll
msvcrt.dll  ole32.dll  SHELL32.dll  USER32.dll
```

---

## Mimari Özet

```text
d:\VEIL\
├── build.bat / CMakeLists.txt
├── docs/preview.png
├── res/
│   ├── veil.ico                 # 16–256 px 7 çözünürlüklü Noir Glass ikon
│   ├── app.manifest             # Per-Monitor V2 DPI & ComCtl v6
│   ├── app.rc / icon.rc         # MSVC & MinGW kaynak betikleri
└── src/
    ├── main.cpp                 # Tek örnek, CLI, kurtarma, mesaj döngüsü
    ├── core/
    │   ├── common.h             # UTF-8/16, RAII, ComPtr, DPI, HSV/Hex, atomik I/O
    │   ├── manifest.h/.cpp      # RFC 8259 UTF-8 JSON + VeilConfig/Profiller
    │   ├── i18n.h               # OTO/TR/EN metin tablosu & ölçek yardımcıları
    │   ├── window_tracker.*     # SetWinEventHook pencere takibi & kural motoru
    │   ├── desktop_ops.*        # Masaüstü ikon güvenliği, çoklu monitör, hotkey
    │   └── selftest.h/.cpp      # Otomatik doğrulama paketi (--selftest)
    └── ui/
        ├── d2d_renderer.*       # Direct2D/DWrite/WIC, 4 stil, saf D2DTextBox
        ├── shield_overlay.*     # Kalkan, Bölge, Panik, Region Snip, Crosshair Picker
        ├── themed_dialogs.*     # Özel Noir Glass modallar & HSV Renk Seçici
        ├── floating_pill.*      # Yayında görünmez Yüzen Kontrol Hapı
        ├── tray_icon.*          # Shell_NotifyIconW sistem tepsisi
        └── main_window.*        # Noir Glass Stüdyo & animasyonlu Spotlight Turu
```
