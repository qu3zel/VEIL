#pragma once

#include "core/common.h"
#include "core/i18n.h"
#include "core/manifest.h"
#include "ui/d2d_renderer.h"

#include <string>

namespace veil {

// Custom Noir Glass modal confirmation dialog (no Win32 MessageBox!)
bool ShowThemedConfirmDialog(
    HWND parent,
    HINSTANCE hInst,
    D2DEngine& engine,
    Lang lang,
    int uiScalePercent,
    bool excludeFromCapture,
    const std::wstring& title,
    const std::wstring& message,
    bool dangerConfirm = false);

// Custom Direct2D HSV Color Picker modal with 2D SV square, Hue bar, presets, and hex input
bool ShowHsvColorPickerDialog(
    HWND parent,
    HINSTANCE hInst,
    D2DEngine& engine,
    Lang lang,
    int uiScalePercent,
    bool excludeFromCapture,
    uint32_t& inOutArgb);

// Custom Noir Glass Auto-Rule Editor modal (pure D2DTextBox — zero EDIT flicker/DPI jump)
bool ShowRuleEditorDialog(
    HWND parent,
    HINSTANCE hInst,
    D2DEngine& engine,
    Lang lang,
    int uiScalePercent,
    bool excludeFromCapture,
    AutoRule& inOutRule);

} // namespace veil
