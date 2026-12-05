#include "ui/d2d_renderer.h"

#include <cmath>
#include <vector>

namespace veil {

// ============================================================================
// D2DEngine
// ============================================================================

bool D2DEngine::Initialize() {
    if (IsReady()) return true;

    D2D1_FACTORY_OPTIONS opts = {};
    HRESULT hr = ::D2D1CreateFactory(
        D2D1_FACTORY_TYPE_SINGLE_THREADED,
        __uuidof(ID2D1Factory),
        &opts,
        d2dFactory_.PutVoid());
    if (FAILED(hr)) return false;

    hr = ::DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(dwriteFactory_.Put()));
    if (FAILED(hr)) {
        Shutdown();
        return false;
    }

    hr = ::CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        __uuidof(IWICImagingFactory),
        wicFactory_.PutVoid());
    if (FAILED(hr)) {
        Shutdown();
        return false;
    }

    return true;
}

void D2DEngine::Shutdown() {
    solidBrushCache_.clear();
    textFormatCache_.clear();
    wicFactory_.Reset();
    dwriteFactory_.Reset();
    d2dFactory_.Reset();
}

ComPtr<IDWriteTextFormat> D2DEngine::CreateTextFormat(
    float sizePx,
    DWRITE_FONT_WEIGHT weight,
    DWRITE_TEXT_ALIGNMENT hAlign,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign,
    bool monospace,
    bool wordWrap) const {
    ComPtr<IDWriteTextFormat> fmt;
    if (!dwriteFactory_) return fmt;

    float clampedSz = std::clamp(sizePx, 6.0f, 256.0f);
    uint32_t qSize = static_cast<uint32_t>(std::lround(clampedSz * 4.0f));
    float snappedSz = static_cast<float>(qSize) * 0.25f;

    uint64_t key = static_cast<uint64_t>(qSize & 0xFFFu) |
                   (static_cast<uint64_t>(static_cast<uint32_t>(weight) & 0xFFFu) << 12) |
                   (static_cast<uint64_t>(static_cast<uint32_t>(hAlign) & 0xFu) << 24) |
                   (static_cast<uint64_t>(static_cast<uint32_t>(vAlign) & 0xFu) << 28) |
                   (monospace ? (1ULL << 32) : 0ULL) |
                   (wordWrap ? (1ULL << 33) : 0ULL);

    if (auto it = textFormatCache_.find(key); it != textFormatCache_.end()) {
        return it->second;
    }

    const wchar_t* family = monospace ? L"Consolas" : L"Segoe UI";
    HRESULT hr = dwriteFactory_->CreateTextFormat(
        family,
        nullptr,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        snappedSz,
        L"",
        fmt.Put());
    if (SUCCEEDED(hr) && fmt) {
        fmt->SetTextAlignment(hAlign);
        fmt->SetParagraphAlignment(vAlign);
        fmt->SetWordWrapping(wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        if (!wordWrap) {
            DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            ComPtr<IDWriteInlineObject> ellipsis;
            if (SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(fmt.Get(), ellipsis.Put()))) {
                fmt->SetTrimming(&trim, ellipsis.Get());
            }
        }
        if (textFormatCache_.size() >= 256) {
            textFormatCache_.clear();
        }
        textFormatCache_.emplace(key, fmt);
    }
    return fmt;
}

ComPtr<ID2D1SolidColorBrush> D2DEngine::GetSolidBrush(ID2D1RenderTarget* rt, uint32_t argb) const {
    ComPtr<ID2D1SolidColorBrush> brush;
    if (!rt) return brush;

    auto& map = solidBrushCache_[rt];
    if (auto it = map.find(argb); it != map.end()) {
        return it->second;
    }

    if (SUCCEEDED(rt->CreateSolidColorBrush(ArgbToD2D(argb), brush.Put())) && brush) {
        if (map.size() >= 192) {
            map.clear();
        }
        map.emplace(argb, brush);
    }
    return brush;
}

ComPtr<ID2D1SolidColorBrush> D2DEngine::GetSolidBrush(ID2D1RenderTarget* rt, D2D1_COLOR_F color) const {
    auto toByte = [](float c) noexcept -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(c * 255.0f)), 0, 255));
    };
    return GetSolidBrush(rt, MakeArgb(toByte(color.a), toByte(color.r), toByte(color.g), toByte(color.b)));
}

void D2DEngine::ClearRenderTargetCache(ID2D1RenderTarget* rt) noexcept {
    if (!rt) return;
    solidBrushCache_.erase(rt);
}

size_t D2DEngine::BrushCacheCount(ID2D1RenderTarget* rt) const noexcept {
    if (!rt) return 0;
    auto it = solidBrushCache_.find(rt);
    return (it != solidBrushCache_.end()) ? it->second.size() : 0;
}

bool D2DEngine::SaveBgraToPng(const std::wstring& path, int width, int height, const uint8_t* bgra) const {
    if (!wicFactory_ || !bgra || width <= 0 || height <= 0) return false;

    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirectoryExists(path.substr(0, slash));
    }

    ComPtr<IWICStream> stream;
    if (FAILED(wicFactory_->CreateStream(stream.Put()))) return false;
    if (FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) return false;

    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(wicFactory_->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put()))) return false;
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;

    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(encoder->CreateNewFrame(frame.Put(), nullptr))) return false;
    if (FAILED(frame->Initialize(nullptr))) return false;
    if (FAILED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)))) return false;

    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&fmt))) return false;

    UINT stride = static_cast<UINT>(width * 4);
    UINT bufSize = stride * static_cast<UINT>(height);
    if (FAILED(frame->WritePixels(static_cast<UINT>(height), stride, bufSize, const_cast<BYTE*>(bgra)))) {
        return false;
    }
    if (FAILED(frame->Commit())) return false;
    return SUCCEEDED(encoder->Commit());
}

// ============================================================================
// LayeredSurface
// ============================================================================

bool LayeredSurface::EnsureSize(D2DEngine& engine, int width, int height) {
    width = std::max(1, width);
    height = std::max(1, height);
    if (width == width_ && height == height_ && rt_ && memDc_ && dib_) {
        return true;
    }

    Release();
    if (!engine.D2DFactory()) return false;

    HDC screenDc = ::GetDC(nullptr);
    HDC dc = ::CreateCompatibleDC(screenDc);
    ::ReleaseDC(nullptr, screenDc);
    if (!dc) return false;
    memDc_.Reset(dc);

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; // Top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP bmp = ::CreateDIBSection(memDc_.Get(), &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        Release();
        return false;
    }
    dib_.Reset(bmp);
    bits_ = bits;
    oldBmp_ = ::SelectObject(memDc_.Get(), dib_.Get());

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f,
        D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT);

    if (FAILED(engine.D2DFactory()->CreateDCRenderTarget(&props, rt_.Put()))) {
        Release();
        return false;
    }

    ownerEngine_ = &engine;
    width_ = width;
    height_ = height;
    return true;
}

void LayeredSurface::Release() {
    if (ownerEngine_ && rt_) {
        ownerEngine_->ClearRenderTargetCache(rt_.Get());
    }
    ownerEngine_ = nullptr;
    rt_.Reset();
    if (memDc_ && oldBmp_) {
        ::SelectObject(memDc_.Get(), oldBmp_);
        oldBmp_ = nullptr;
    }
    dib_.Reset();
    memDc_.Reset();
    bits_ = nullptr;
    width_ = 0;
    height_ = 0;
}

ID2D1DCRenderTarget* LayeredSurface::BeginDraw() {
    if (!rt_ || !memDc_ || width_ <= 0 || height_ <= 0) return nullptr;
    RECT rc = {0, 0, width_, height_};
    if (FAILED(rt_->BindDC(memDc_.Get(), &rc))) return nullptr;
    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt_->Clear(D2D1::ColorF(0, 0, 0, 0));
    return rt_.Get();
}

bool LayeredSurface::EndDrawOnly() {
    if (!rt_) return false;
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        Release();
        return false;
    }
    return SUCCEEDED(hr);
}

bool LayeredSurface::PresentOnly(HWND hwnd, int screenX, int screenY, BYTE masterAlpha) const {
    if (!memDc_ || width_ <= 0 || height_ <= 0) return false;
    if (!hwnd || !::IsWindow(hwnd)) return false;

    POINT ptDst = {screenX, screenY};
    POINT ptSrc = {0, 0};
    SIZE sz = {width_, height_};
    BLENDFUNCTION blend = {};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = masterAlpha;
    blend.AlphaFormat = AC_SRC_ALPHA;

    HDC screenDc = ::GetDC(nullptr);
    BOOL ok = ::UpdateLayeredWindow(
        hwnd, screenDc, &ptDst, &sz, memDc_.Get(), &ptSrc, 0, &blend, ULW_ALPHA);
    ::ReleaseDC(nullptr, screenDc);
    return ok != FALSE;
}

bool LayeredSurface::EndDrawAndPresent(HWND hwnd, int screenX, int screenY, BYTE masterAlpha) {
    if (!EndDrawOnly()) return false;
    return PresentOnly(hwnd, screenX, screenY, masterAlpha);
}

// ============================================================================
// HwndCanvas
// ============================================================================

bool HwndCanvas::EnsureTarget(D2DEngine& engine, HWND hwnd, int width, int height) {
    if (!engine.D2DFactory() || !hwnd) return false;
    width = std::max(1, width);
    height = std::max(1, height);

    if (rt_) {
        if (width != width_ || height != height_) {
            Resize(width, height);
        }
        return true;
    }

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        96.0f,
        96.0f);

    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
        hwnd,
        D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)),
        D2D1_PRESENT_OPTIONS_IMMEDIATELY);

    if (FAILED(engine.D2DFactory()->CreateHwndRenderTarget(rtProps, hwndProps, rt_.Put()))) {
        return false;
    }
    ownerEngine_ = &engine;
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    width_ = width;
    height_ = height;
    return true;
}

void HwndCanvas::Resize(int width, int height) {
    width = std::max(1, width);
    height = std::max(1, height);
    width_ = width;
    height_ = height;
    if (rt_) {
        rt_->Resize(D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)));
    }
}

void HwndCanvas::Release() {
    if (ownerEngine_ && rt_) {
        ownerEngine_->ClearRenderTargetCache(rt_.Get());
    }
    ownerEngine_ = nullptr;
    rt_.Reset();
    width_ = 0;
    height_ = 0;
}

ID2D1HwndRenderTarget* HwndCanvas::BeginDraw() {
    if (!rt_) return nullptr;
    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    // Consistent Grayscale antialiasing prevents ClearType jump inside layers or animations
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return rt_.Get();
}

bool HwndCanvas::EndDraw() {
    if (!rt_) return false;
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        Release();
        return false;
    }
    return SUCCEEDED(hr);
}

// ============================================================================
// ScopedRoundedClip
// ============================================================================

ScopedRoundedClip::ScopedRoundedClip(ID2D1Factory* factory, ID2D1RenderTarget* rt, const D2D1_ROUNDED_RECT& rrect)
    : rt_(rt) {
    if (!factory || !rt) return;
    if (FAILED(factory->CreateRoundedRectangleGeometry(rrect, geom_.Put()))) return;
    if (FAILED(rt->CreateLayer(layer_.Put()))) return;

    prevTextMode_ = rt->GetTextAntialiasMode();
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    D2D1_LAYER_PARAMETERS params = D2D1::LayerParameters(
        rrect.rect,
        geom_.Get(),
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::IdentityMatrix(),
        1.0f,
        nullptr,
        D2D1_LAYER_OPTIONS_NONE);
    rt->PushLayer(&params, layer_.Get());
    pushed_ = true;
}

ScopedRoundedClip::~ScopedRoundedClip() {
    if (pushed_ && rt_) {
        rt_->PopLayer();
        rt_->SetTextAntialiasMode(prevTextMode_);
    }
}

// ============================================================================
// D2DTextBox
// ============================================================================

bool D2DTextBox::HandleChar(wchar_t ch) {
    if (!focused) return false;
    if (ch < 0x20 || ch == 0x7F) return false;
    if (selectAll) {
        text.clear();
        caretPos = 0;
        selectAll = false;
    }
    if (text.size() >= maxLength) return false;
    if (caretPos > text.size()) caretPos = text.size();
    text.insert(text.begin() + static_cast<std::ptrdiff_t>(caretPos), ch);
    ++caretPos;
    return true;
}

bool D2DTextBox::HandleKeyDown(WPARAM vk, HWND ownerHwnd) {
    if (!focused) return false;
    bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;

    if (ctrl && (vk == 'A' || vk == 'a')) {
        selectAll = !text.empty();
        caretPos = text.size();
        return true;
    }
    if (ctrl && (vk == 'X' || vk == 'x')) {
        if (!text.empty() && ::OpenClipboard(ownerHwnd)) {
            ::EmptyClipboard();
            size_t bytes = (text.size() + 1) * sizeof(wchar_t);
            HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (hMem) {
                void* p = ::GlobalLock(hMem);
                if (p) {
                    std::memcpy(p, text.c_str(), bytes);
                    ::GlobalUnlock(hMem);
                    ::SetClipboardData(CF_UNICODETEXT, hMem);
                }
            }
            ::CloseClipboard();
        }
        text.clear();
        caretPos = 0;
        selectAll = false;
        return true;
    }
    if (ctrl && (vk == 'C' || vk == 'c')) {
        if (!text.empty() && ::OpenClipboard(ownerHwnd)) {
            ::EmptyClipboard();
            size_t bytes = (text.size() + 1) * sizeof(wchar_t);
            HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (hMem) {
                void* p = ::GlobalLock(hMem);
                if (p) {
                    std::memcpy(p, text.c_str(), bytes);
                    ::GlobalUnlock(hMem);
                    ::SetClipboardData(CF_UNICODETEXT, hMem);
                }
            }
            ::CloseClipboard();
        }
        return true;
    }
    if (ctrl && (vk == 'V' || vk == 'v')) {
        if (::OpenClipboard(ownerHwnd)) {
            HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
            if (hData) {
                const wchar_t* clip = static_cast<const wchar_t*>(::GlobalLock(hData));
                if (clip) {
                    if (selectAll) {
                        text.clear();
                        caretPos = 0;
                        selectAll = false;
                    }
                    std::wstring pasted(clip);
                    ::GlobalUnlock(hData);
                    for (wchar_t c : pasted) {
                        if (c >= 0x20 && text.size() < maxLength) {
                            if (caretPos > text.size()) caretPos = text.size();
                            text.insert(text.begin() + static_cast<std::ptrdiff_t>(caretPos), c);
                            ++caretPos;
                        }
                    }
                }
            }
            ::CloseClipboard();
        }
        return true;
    }

    switch (vk) {
        case VK_BACK:
            if (selectAll) {
                text.clear();
                caretPos = 0;
                selectAll = false;
                return true;
            }
            if (caretPos > 0 && caretPos <= text.size()) {
                text.erase(caretPos - 1, 1);
                --caretPos;
                return true;
            }
            return false;
        case VK_DELETE:
            if (selectAll) {
                text.clear();
                caretPos = 0;
                selectAll = false;
                return true;
            }
            if (caretPos < text.size()) {
                text.erase(caretPos, 1);
                return true;
            }
            return false;
        case VK_LEFT:
            selectAll = false;
            if (caretPos > 0) --caretPos;
            return true;
        case VK_RIGHT:
            selectAll = false;
            if (caretPos < text.size()) ++caretPos;
            return true;
        case VK_HOME:
            selectAll = false;
            caretPos = 0;
            return true;
        case VK_END:
            selectAll = false;
            caretPos = text.size();
            return true;
        default:
            return false;
    }
}

void D2DTextBox::Draw(ID2D1RenderTarget* rt, D2DEngine& engine, float scale, bool caretVisible) const {
    if (!rt) return;
    float r = 7.0f * scale;
    uint32_t border = focused ? palette::kAccentBlue : palette::kBorderSubtle;
    DrawGlassCard(rt, engine, bounds, r, palette::kBgInput, border, focused ? 1.5f * scale : 1.0f);

    float padX = 10.0f * scale;
    D2D1_RECT_F textRect = D2D1::RectF(bounds.left + padX, bounds.top, bounds.right - padX, bounds.bottom);
    auto fmt = engine.CreateTextFormat(12.5f * scale, DWRITE_FONT_WEIGHT_REGULAR,
                                       DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (!fmt) return;

    const std::wstring& shown = text.empty() ? placeholder : text;
    uint32_t textColor = text.empty() ? palette::kTextMuted : palette::kTextPrimary;

    if (focused && selectAll && !text.empty()) {
        auto selBrush = engine.GetSolidBrush(rt, 0x455EA8FF);
        if (selBrush) {
            D2D1_RECT_F selRc = D2D1::RectF(textRect.left, bounds.top + 4.0f * scale,
                                            textRect.right, bounds.bottom - 4.0f * scale);
            rt->FillRoundedRectangle(D2D1::RoundedRect(selRc, 4.0f * scale, 4.0f * scale), selBrush.Get());
        }
    }

    auto txtBrush = engine.GetSolidBrush(rt, textColor);
    if (txtBrush && !shown.empty()) {
        rt->DrawTextW(shown.c_str(), static_cast<UINT32>(shown.size()), fmt.Get(), textRect, txtBrush.Get());
    }

    if (focused && caretVisible) {
        float caretX = textRect.left;
        if (!text.empty() && engine.DWriteFactory()) {
            size_t clampedPos = std::min(caretPos, text.size());
            std::wstring prefix = text.substr(0, clampedPos);
            ComPtr<IDWriteTextLayout> layout;
            if (SUCCEEDED(engine.DWriteFactory()->CreateTextLayout(
                    prefix.c_str(), static_cast<UINT32>(prefix.size()), fmt.Get(),
                    std::max(10.0f, textRect.right - textRect.left),
                    std::max(10.0f, textRect.bottom - textRect.top), layout.Put())) && layout) {
                DWRITE_TEXT_METRICS m = {};
                if (SUCCEEDED(layout->GetMetrics(&m))) {
                    caretX = std::min(textRect.right - 2.0f * scale, textRect.left + m.widthIncludingTrailingWhitespace);
                }
            }
        }
        auto caretBrush = engine.GetSolidBrush(rt, palette::kAccentBlue);
        if (caretBrush) {
            float cyPad = 6.0f * scale;
            rt->DrawLine(D2D1::Point2F(caretX, bounds.top + cyPad),
                         D2D1::Point2F(caretX, bounds.bottom - cyPad),
                         caretBrush.Get(), 1.6f * scale);
        }
    }
}

// ============================================================================
// Drawing Primitives & 4 Veil Styles
// ============================================================================

void DrawVeilEmblem(ID2D1RenderTarget* rt, D2DEngine& engine, D2D1_RECT_F rect, float strokeScale) {
    if (!rt || !engine.D2DFactory()) return;
    float w = rect.right - rect.left;
    float h = rect.bottom - rect.top;
    if (w < 4.0f || h < 4.0f) return;

    float cx = (rect.left + rect.right) * 0.5f;
    float top = rect.top + h * 0.08f;
    float midY = rect.top + h * 0.52f;
    float bot = rect.bottom - h * 0.06f;
    float halfW = w * 0.40f;

    ComPtr<ID2D1PathGeometry> shield;
    if (SUCCEEDED(engine.D2DFactory()->CreatePathGeometry(shield.Put()))) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(shield->Open(sink.Put()))) {
            sink->BeginFigure(D2D1::Point2F(cx, top), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(cx + halfW, top + h * 0.14f));
            sink->AddLine(D2D1::Point2F(cx + halfW, midY));
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
                D2D1::Point2F(cx + halfW * 0.72f, bot - h * 0.14f),
                D2D1::Point2F(cx, bot)));
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
                D2D1::Point2F(cx - halfW * 0.72f, bot - h * 0.14f),
                D2D1::Point2F(cx - halfW, midY)));
            sink->AddLine(D2D1::Point2F(cx - halfW, top + h * 0.14f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
        }

        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, ArgbToD2D(0xE05EA8FF)},
            {1.0f, ArgbToD2D(0xE08B5CF6)}
        };
        ComPtr<ID2D1GradientStopCollection> gsc;
        if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, gsc.Put()))) {
            ComPtr<ID2D1LinearGradientBrush> grad;
            if (SUCCEEDED(rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(rect.left, rect.top),
                                                        D2D1::Point2F(rect.right, rect.bottom)),
                    gsc.Get(), grad.Put()))) {
                rt->FillGeometry(shield.Get(), grad.Get());
            }
        }

        auto rim = engine.GetSolidBrush(rt, 0xCCFFFFFF);
        if (rim) {
            rt->DrawGeometry(shield.Get(), rim.Get(), std::max(1.0f, 1.3f * strokeScale));
            // Inner crisp V-veil chevron
            float vx = halfW * 0.45f;
            float vyTop = rect.top + h * 0.34f;
            float vyBot = rect.top + h * 0.64f;
            rt->DrawLine(D2D1::Point2F(cx - vx, vyTop), D2D1::Point2F(cx, vyBot), rim.Get(), std::max(1.2f, 1.8f * strokeScale));
            rt->DrawLine(D2D1::Point2F(cx, vyBot), D2D1::Point2F(cx + vx, vyTop), rim.Get(), std::max(1.2f, 1.8f * strokeScale));
        }
    }
}

void DrawVeilSurface(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    const StyleSettings& style,
    const std::wstring& badgeText,
    float scale,
    float opacityMultiplier,
    bool clickThroughBadge,
    const std::wstring& clickThroughText,
    bool showResizeHandles) {
    if (!rt || !engine.D2DFactory()) return;
    float w = rect.right - rect.left;
    float h = rect.bottom - rect.top;
    if (w < 8.0f || h < 8.0f) return;

    float effAlpha = std::clamp(style.opacity * opacityMultiplier, 0.05f, 1.0f);
    float radius = std::min({style.cornerRadius * scale, w * 0.45f, h * 0.45f});
    D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(rect, radius, radius);

    {
        ScopedRoundedClip clip(engine.D2DFactory(), rt, rrect);

        D2D1_COLOR_F base = ArgbToD2D(style.primaryColor, effAlpha);
        D2D1_COLOR_F accent = ArgbToD2D(style.accentColor, effAlpha);

        switch (style.style) {
            case VeilStyle::FrostedAcrylic: {
                // Multi-stop translucent frosted glass surface
                D2D1_COLOR_F topCol = D2D1::ColorF(
                    std::min(1.0f, base.r + 0.14f),
                    std::min(1.0f, base.g + 0.17f),
                    std::min(1.0f, base.b + 0.22f),
                    std::min(0.95f, effAlpha * 0.90f));
                D2D1_COLOR_F botCol = D2D1::ColorF(
                    std::min(1.0f, base.r + 0.04f),
                    std::min(1.0f, base.g + 0.06f),
                    std::min(1.0f, base.b + 0.10f),
                    std::min(0.96f, effAlpha * 0.94f));

                D2D1_GRADIENT_STOP stops[2] = {{0.0f, topCol}, {1.0f, botCol}};
                ComPtr<ID2D1GradientStopCollection> gsc;
                ComPtr<ID2D1LinearGradientBrush> grad;
                if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, gsc.Put())) &&
                    SUCCEEDED(rt->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(rect.left, rect.top),
                                                            D2D1::Point2F(rect.right, rect.bottom)),
                        gsc.Get(), grad.Put()))) {
                    rt->FillRectangle(rect, grad.Get());
                }

                // Soft diagonal glass sheen
                D2D1_GRADIENT_STOP sheenStops[3] = {
                    {0.0f, D2D1::ColorF(0.85f, 0.92f, 1.0f, 0.18f * effAlpha)},
                    {0.45f, D2D1::ColorF(0.75f, 0.85f, 1.0f, 0.04f * effAlpha)},
                    {1.0f, D2D1::ColorF(accent.r, accent.g, accent.b, 0.12f * effAlpha)}
                };
                ComPtr<ID2D1GradientStopCollection> sgsc;
                ComPtr<ID2D1LinearGradientBrush> sgrad;
                if (SUCCEEDED(rt->CreateGradientStopCollection(sheenStops, 3, sgsc.Put())) &&
                    SUCCEEDED(rt->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(rect.left, rect.top),
                                                            D2D1::Point2F(rect.left + w * 0.65f, rect.bottom)),
                        sgsc.Get(), sgrad.Put()))) {
                    rt->FillRectangle(rect, sgrad.Get());
                }

                // Subtle frosted micro-grid texture
                auto frostLine = engine.GetSolidBrush(rt, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.045f * effAlpha));
                if (frostLine) {
                    float step = std::max(8.0f, 12.0f * scale);
                    for (float y = rect.top + step; y < rect.bottom; y += step) {
                        rt->DrawLine(D2D1::Point2F(rect.left, y), D2D1::Point2F(rect.right, y), frostLine.Get(), 0.75f);
                    }
                }
                break;
            }

            case VeilStyle::ObsidianVeil: {
                D2D1_COLOR_F topCol = D2D1::ColorF(base.r * 0.85f, base.g * 0.88f, base.b * 0.95f, effAlpha);
                D2D1_COLOR_F botCol = D2D1::ColorF(
                    std::min(1.0f, base.r + 0.05f),
                    std::min(1.0f, base.g + 0.06f),
                    std::min(1.0f, base.b + 0.10f),
                    effAlpha);

                D2D1_GRADIENT_STOP stops[2] = {{0.0f, topCol}, {1.0f, botCol}};
                ComPtr<ID2D1GradientStopCollection> gsc;
                ComPtr<ID2D1LinearGradientBrush> grad;
                if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, gsc.Put())) &&
                    SUCCEEDED(rt->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(rect.left, rect.top),
                                                            D2D1::Point2F(rect.right, rect.bottom)),
                        gsc.Get(), grad.Put()))) {
                    rt->FillRectangle(rect, grad.Get());
                }

                // Subtle ambient sapphire-accent radial halo in center
                D2D1_GRADIENT_STOP rStops[2] = {
                    {0.0f, D2D1::ColorF(accent.r, accent.g, accent.b, 0.16f * effAlpha)},
                    {1.0f, D2D1::ColorF(accent.r, accent.g, accent.b, 0.0f)}
                };
                ComPtr<ID2D1GradientStopCollection> rgsc;
                ComPtr<ID2D1RadialGradientBrush> rgrad;
                D2D1_POINT_2F center = D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
                if (SUCCEEDED(rt->CreateGradientStopCollection(rStops, 2, rgsc.Put())) &&
                    SUCCEEDED(rt->CreateRadialGradientBrush(
                        D2D1::RadialGradientBrushProperties(center, D2D1::Point2F(0, 0), w * 0.45f, h * 0.45f),
                        rgsc.Get(), rgrad.Put()))) {
                    rt->FillRectangle(rect, rgrad.Get());
                }
                break;
            }

            case VeilStyle::DiagonalHatchGrid: {
                auto bgBrush = engine.GetSolidBrush(rt, base);
                if (bgBrush) rt->FillRectangle(rect, bgBrush.Get());

                // Crisp 45-degree security hatch striping
                auto hatchBrush = engine.GetSolidBrush(rt, D2D1::ColorF(accent.r, accent.g, accent.b, 0.16f * effAlpha));
                auto subHatch = engine.GetSolidBrush(rt, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.05f * effAlpha));

                float spacing = std::max(14.0f, 18.0f * scale);
                float span = w + h;
                if (hatchBrush) {
                    int idx = 0;
                    for (float d = -h; d < span; d += spacing, ++idx) {
                        ID2D1SolidColorBrush* b = (idx % 2 == 0) ? hatchBrush.Get() : (subHatch ? subHatch.Get() : hatchBrush.Get());
                        rt->DrawLine(D2D1::Point2F(rect.left + d, rect.top),
                                     D2D1::Point2F(rect.left + d - h, rect.bottom),
                                     b, std::max(1.0f, 1.25f * scale));
                    }
                }

                // Technical corner L-brackets
                auto brkBrush = engine.GetSolidBrush(rt, D2D1::ColorF(accent.r, accent.g, accent.b, 0.65f * effAlpha));
                if (brkBrush && w > 64.0f && h > 48.0f) {
                    float m = 12.0f * scale;
                    float bl = std::min(18.0f * scale, std::min(w, h) * 0.18f);
                    float sw = 2.0f * scale;
                    // TL
                    rt->DrawLine(D2D1::Point2F(rect.left + m, rect.top + m), D2D1::Point2F(rect.left + m + bl, rect.top + m), brkBrush.Get(), sw);
                    rt->DrawLine(D2D1::Point2F(rect.left + m, rect.top + m), D2D1::Point2F(rect.left + m, rect.top + m + bl), brkBrush.Get(), sw);
                    // TR
                    rt->DrawLine(D2D1::Point2F(rect.right - m, rect.top + m), D2D1::Point2F(rect.right - m - bl, rect.top + m), brkBrush.Get(), sw);
                    rt->DrawLine(D2D1::Point2F(rect.right - m, rect.top + m), D2D1::Point2F(rect.right - m, rect.top + m + bl), brkBrush.Get(), sw);
                    // BL
                    rt->DrawLine(D2D1::Point2F(rect.left + m, rect.bottom - m), D2D1::Point2F(rect.left + m + bl, rect.bottom - m), brkBrush.Get(), sw);
                    rt->DrawLine(D2D1::Point2F(rect.left + m, rect.bottom - m), D2D1::Point2F(rect.left + m, rect.bottom - m - bl), brkBrush.Get(), sw);
                    // BR
                    rt->DrawLine(D2D1::Point2F(rect.right - m, rect.bottom - m), D2D1::Point2F(rect.right - m - bl, rect.bottom - m), brkBrush.Get(), sw);
                    rt->DrawLine(D2D1::Point2F(rect.right - m, rect.bottom - m), D2D1::Point2F(rect.right - m, rect.bottom - m - bl), brkBrush.Get(), sw);
                }
                break;
            }

            case VeilStyle::MinimalSolid: {
                auto bgBrush = engine.GetSolidBrush(rt, base);
                if (bgBrush) rt->FillRectangle(rect, bgBrush.Get());
                break;
            }
        }

        // Centered privacy shield emblem + badge pill (when enabled and big enough)
        if (style.showBadge && w >= 110.0f * scale && h >= 54.0f * scale) {
            float cx = (rect.left + rect.right) * 0.5f;
            float cy = (rect.top + rect.bottom) * 0.5f;
            float pillH = std::min(34.0f * scale, h * 0.55f);
            float pillW = std::min(w - 24.0f * scale, 220.0f * scale);

            D2D1_RECT_F pillRc = D2D1::RectF(cx - pillW * 0.5f, cy - pillH * 0.5f, cx + pillW * 0.5f, cy + pillH * 0.5f);
            auto pillBg = engine.GetSolidBrush(rt, D2D1::ColorF(0.05f, 0.07f, 0.11f, 0.68f * effAlpha));
            auto pillRim = engine.GetSolidBrush(rt, D2D1::ColorF(accent.r, accent.g, accent.b, 0.45f * effAlpha));
            D2D1_ROUNDED_RECT pr = D2D1::RoundedRect(pillRc, pillH * 0.5f, pillH * 0.5f);
            if (pillBg) rt->FillRoundedRectangle(pr, pillBg.Get());
            if (pillRim) rt->DrawRoundedRectangle(pr, pillRim.Get(), 1.0f * scale);

            float iconSz = pillH * 0.62f;
            D2D1_RECT_F iconRc = D2D1::RectF(
                pillRc.left + 10.0f * scale,
                cy - iconSz * 0.5f,
                pillRc.left + 10.0f * scale + iconSz,
                cy + iconSz * 0.5f);
            DrawVeilEmblem(rt, engine, iconRc, scale * 0.7f);

            auto fmt = engine.CreateTextFormat(11.0f * scale, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            auto txtBrush = engine.GetSolidBrush(rt, D2D1::ColorF(0.95f, 0.97f, 1.0f, 0.92f * effAlpha));
            if (fmt && txtBrush && !badgeText.empty()) {
                D2D1_RECT_F txtRc = D2D1::RectF(iconRc.right + 7.0f * scale, pillRc.top, pillRc.right - 10.0f * scale, pillRc.bottom);
                rt->DrawTextW(badgeText.c_str(), static_cast<UINT32>(badgeText.size()), fmt.Get(), txtRc, txtBrush.Get());
            }
        }

        // Optional Click-Through indicator pill in top-right corner
        if (clickThroughBadge && !clickThroughText.empty() && w >= 150.0f * scale && h >= 72.0f * scale) {
            float tagW = 104.0f * scale;
            float tagH = 20.0f * scale;
            D2D1_RECT_F tagRc = D2D1::RectF(rect.right - tagW - 10.0f * scale, rect.top + 10.0f * scale,
                                            rect.right - 10.0f * scale, rect.top + 10.0f * scale + tagH);
            auto tagBg = engine.GetSolidBrush(rt, D2D1::ColorF(0.08f, 0.12f, 0.20f, 0.78f * effAlpha));
            if (tagBg) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(tagRc, tagH * 0.5f, tagH * 0.5f), tagBg.Get());
            }
            auto fmt = engine.CreateTextFormat(9.0f * scale, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                               DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            auto tagTxt = engine.GetSolidBrush(rt, D2D1::ColorF(accent.r, accent.g, accent.b, 0.95f * effAlpha));
            if (fmt && tagTxt) {
                rt->DrawTextW(clickThroughText.c_str(), static_cast<UINT32>(clickThroughText.size()), fmt.Get(), tagRc, tagTxt.Get());
            }
        }
    }

    // Outer luminous glass rim
    D2D1_COLOR_F rimCol = (style.style == VeilStyle::FrostedAcrylic)
        ? D2D1::ColorF(0.75f, 0.88f, 1.0f, 0.42f * effAlpha)
        : ArgbToD2D(style.accentColor, (style.style == VeilStyle::MinimalSolid ? 0.28f : 0.48f) * effAlpha);
    auto rimBrush = engine.GetSolidBrush(rt, rimCol);
    if (rimBrush) {
        D2D1_ROUNDED_RECT inset = D2D1::RoundedRect(
            D2D1::RectF(rect.left + 0.75f, rect.top + 0.75f, rect.right - 0.75f, rect.bottom - 0.75f),
            std::max(0.0f, radius - 0.5f), std::max(0.0f, radius - 0.5f));
        rt->DrawRoundedRectangle(inset, rimBrush.Get(), std::max(1.0f, 1.35f * scale));
    }

    // Subtle corner resize pips on hovered interactive RegionVeil
    if (showResizeHandles && w > 50.0f && h > 40.0f) {
        auto pipBrush = engine.GetSolidBrush(rt, ArgbToD2D(style.accentColor, 0.90f));
        if (pipBrush) {
            float pr = 3.5f * scale;
            float off = 6.0f * scale;
            D2D1_POINT_2F pts[4] = {
                {rect.left + off, rect.top + off},
                {rect.right - off, rect.top + off},
                {rect.left + off, rect.bottom - off},
                {rect.right - off, rect.bottom - off}
            };
            for (const auto& pt : pts) {
                rt->FillEllipse(D2D1::Ellipse(pt, pr, pr), pipBrush.Get());
            }
        }
    }
}

void DrawGlassCard(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    float radius,
    uint32_t fillArgb,
    uint32_t borderArgb,
    float borderWidth) {
    if (!rt) return;
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    if ((fillArgb >> 24) > 0) {
        auto fillBrush = engine.GetSolidBrush(rt, fillArgb);
        if (fillBrush) rt->FillRoundedRectangle(rr, fillBrush.Get());
    }

    if ((borderArgb >> 24) > 0 && borderWidth > 0.0f) {
        auto borderBrush = engine.GetSolidBrush(rt, borderArgb);
        if (borderBrush) {
            D2D1_ROUNDED_RECT inset = D2D1::RoundedRect(
                D2D1::RectF(rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f),
                std::max(0.0f, radius - 0.5f), std::max(0.0f, radius - 0.5f));
            rt->DrawRoundedRectangle(inset, borderBrush.Get(), borderWidth);
        }
    }
}

void DrawPillButton(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    const std::wstring& label,
    float scale,
    bool hovered,
    bool active,
    uint32_t accentArgb,
    bool filledPrimary,
    float fontDip,
    float hoverBlend) {
    if (!rt) return;
    float radius = std::min(8.0f * scale, (rect.bottom - rect.top) * 0.5f);
    float hb = (hoverBlend >= 0.0f) ? std::clamp(hoverBlend, 0.0f, 1.0f) : (hovered ? 1.0f : 0.0f);

    uint32_t fill = palette::kBgCard;
    uint32_t border = palette::kBorderSubtle;
    uint32_t textCol = palette::kTextPrimary;

    if (filledPrimary || active) {
        uint8_t baseA = active ? 0xD8 : 0xC8;
        uint8_t a = static_cast<uint8_t>(std::lround(LerpFloat(static_cast<float>(baseA), 242.0f, hb)));
        fill = (accentArgb & 0x00FFFFFFu) | (static_cast<uint32_t>(a) << 24);
        border = (accentArgb & 0x00FFFFFFu) | 0xFF000000u;
        textCol = 0xFFFFFFFF;
    } else if (hb > 0.001f) {
        fill = LerpArgb(palette::kBgCard, palette::kBgCardHover, hb);
        uint32_t hoverBorder = (accentArgb & 0x00FFFFFFu) | 0x88000000u;
        border = LerpArgb(palette::kBorderSubtle, hoverBorder, hb);
    }

    DrawGlassCard(rt, engine, rect, radius, fill, border, 1.0f);

    auto fmt = engine.CreateTextFormat(fontDip * scale,
                                       (filledPrimary || active) ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM,
                                       DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    auto txtBrush = engine.GetSolidBrush(rt, textCol);
    if (fmt && txtBrush && !label.empty()) {
        rt->DrawTextW(label.c_str(), static_cast<UINT32>(label.size()), fmt.Get(), rect, txtBrush.Get());
    }
}

void DrawToggleSwitch(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    bool on,
    bool hovered,
    uint32_t activeArgb,
    float animPos) {
    if (!rt) return;
    float h = rect.bottom - rect.top;
    float r = h * 0.5f;
    float pos = (animPos >= 0.0f) ? std::clamp(animPos, 0.0f, 1.0f) : (on ? 1.0f : 0.0f);
    uint32_t offTrack = hovered ? 0xFF2B354C : 0xFF21293B;
    uint32_t trackCol = LerpArgb(offTrack, activeArgb, pos);
    uint32_t rimCol = LerpArgb(palette::kBorderSubtle, 0x55FFFFFF, pos);
    DrawGlassCard(rt, engine, rect, r, trackCol, rimCol, 1.0f);

    float pad = std::max(2.0f, h * 0.14f);
    float knobR = r - pad;
    float cx = LerpFloat(rect.left + r, rect.right - r, pos);
    float cy = (rect.top + rect.bottom) * 0.5f;

    auto knob = engine.GetSolidBrush(rt, 0xFFF7FAFF);
    if (knob) {
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), knobR, knobR), knob.Get());
    }
}

void DrawSliderBar(
    ID2D1RenderTarget* rt,
    D2DEngine& engine,
    D2D1_RECT_F rect,
    float normValue,
    bool hovered,
    uint32_t accentArgb) {
    if (!rt) return;
    normValue = std::clamp(normValue, 0.0f, 1.0f);
    float cy = (rect.top + rect.bottom) * 0.5f;
    float trackH = std::max(4.0f, (rect.bottom - rect.top) * 0.24f);
    float knobR = std::max(6.0f, (rect.bottom - rect.top) * 0.36f);
    float left = rect.left + knobR;
    float right = rect.right - knobR;
    if (right <= left) return;

    D2D1_RECT_F trackRc = D2D1::RectF(left, cy - trackH * 0.5f, right, cy + trackH * 0.5f);
    auto bgBrush = engine.GetSolidBrush(rt, 0xFF232C40);
    if (bgBrush) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(trackRc, trackH * 0.5f, trackH * 0.5f), bgBrush.Get());
    }

    float knobX = left + (right - left) * normValue;
    D2D1_RECT_F fillRc = D2D1::RectF(left, cy - trackH * 0.5f, knobX, cy + trackH * 0.5f);
    auto accentBrush = engine.GetSolidBrush(rt, accentArgb);
    if (accentBrush) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(fillRc, trackH * 0.5f, trackH * 0.5f), accentBrush.Get());
    }

    auto knobBrush = engine.GetSolidBrush(rt, 0xFFFAFCFF);
    if (knobBrush) {
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, cy), hovered ? knobR * 1.12f : knobR, hovered ? knobR * 1.12f : knobR), knobBrush.Get());
    }
    if (accentBrush) {
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, cy), hovered ? knobR * 1.12f : knobR, hovered ? knobR * 1.12f : knobR), accentBrush.Get(), 1.8f);
    }
}

} // namespace veil
