#pragma once

#include "core/common.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace veil {

// ============================================================================
// Dependency-Free RFC 8259 UTF-8 JSON DOM
// ============================================================================

struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal;
    std::vector<JsonValue> arrVal;
    std::vector<std::pair<std::string, JsonValue>> objVal;

    static JsonValue MakeNull() { return JsonValue{}; }
    static JsonValue MakeBool(bool b) {
        JsonValue v;
        v.type = Type::Bool;
        v.boolVal = b;
        return v;
    }
    static JsonValue MakeNumber(double n) {
        JsonValue v;
        v.type = Type::Number;
        v.numVal = n;
        return v;
    }
    static JsonValue MakeInt(int64_t n) { return MakeNumber(static_cast<double>(n)); }
    static JsonValue MakeString(std::string s) {
        JsonValue v;
        v.type = Type::String;
        v.strVal = std::move(s);
        return v;
    }
    static JsonValue MakeArray() {
        JsonValue v;
        v.type = Type::Array;
        return v;
    }
    static JsonValue MakeObject() {
        JsonValue v;
        v.type = Type::Object;
        return v;
    }

    void Push(JsonValue item) { arrVal.push_back(std::move(item)); }
    void Set(std::string key, JsonValue val) {
        for (auto& kv : objVal) {
            if (kv.first == key) {
                kv.second = std::move(val);
                return;
            }
        }
        objVal.emplace_back(std::move(key), std::move(val));
    }

    const JsonValue* Find(std::string_view key) const noexcept {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : objVal) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    bool AsBool(bool def = false) const noexcept {
        return type == Type::Bool ? boolVal : def;
    }
    double AsDouble(double def = 0.0) const noexcept {
        return type == Type::Number ? numVal : def;
    }
    int AsInt(int def = 0) const noexcept {
        return type == Type::Number ? static_cast<int>(std::lround(numVal)) : def;
    }
    const std::string& AsString(const std::string& def) const noexcept {
        return type == Type::String ? strVal : def;
    }
};

bool ParseJson(std::string_view text, JsonValue& out, std::string* errorOut = nullptr);
std::string SerializeJson(const JsonValue& val, bool pretty = true);

// ============================================================================
// VEIL Configuration Model
// ============================================================================

enum class VeilStyle {
    FrostedAcrylic = 0,
    ObsidianVeil = 1,
    DiagonalHatchGrid = 2,
    MinimalSolid = 3
};

const char* VeilStyleToString(VeilStyle style) noexcept;
VeilStyle VeilStyleFromString(std::string_view name) noexcept;

struct StyleSettings {
    VeilStyle style = VeilStyle::ObsidianVeil;
    uint32_t primaryColor = 0xFF0D1119;
    uint32_t accentColor = 0xFF5EA8FF;
    float opacity = 0.94f;       // [0.15, 1.0]
    float cornerRadius = 12.0f;  // [0.0, 32.0]
    bool showBadge = true;
    std::string customLabel;     // empty = localized default
    bool blurBehind = true;
};

struct AutoRule {
    std::string id;
    std::string name;
    bool enabled = true;
    std::string processPattern; // e.g., "Discord.exe", "*1password*"
    std::string titlePattern;   // e.g., "*Secret*", "*.env*"
    bool useDefaultStyle = true;
    VeilStyle styleOverride = VeilStyle::ObsidianVeil;
    bool useCustomColor = false;
    uint32_t customColor = 0xFF0D1119;
    bool useCustomOpacity = false;
    float customOpacity = 0.95f;
};

struct PinnedRegion {
    std::string id;
    std::string name;
    RECT bounds = {200, 200, 620, 480};
    bool enabled = true;
    bool clickThrough = false;
    bool useDefaultStyle = true;
    VeilStyle style = VeilStyle::ObsidianVeil;
    uint32_t customColor = 0xFF0D1119;
    float opacity = 0.95f;
    float cornerRadius = 12.0f;
};

struct VeilProfile {
    std::string id;
    std::string name;
    StyleSettings style;
    std::vector<AutoRule> rules;
    std::vector<PinnedRegion> regions;
    bool hideDesktopIcons = false;
};

struct HotkeyConfig {
    std::string panicToggle = "Ctrl+Shift+Space";
    std::string regionSnip = "Ctrl+Shift+R";
    std::string windowPicker = "Ctrl+Shift+W";
    std::string peekHold = "Ctrl+Shift+V";
    std::string desktopIconsToggle = "Ctrl+Shift+D";
};

struct VeilConfig {
    int configVersion = 1;
    std::string language = "auto"; // "auto" | "tr" | "en"
    int uiScalePercent = 100;      // 80..130
    std::string activeProfileId = "coding";

    bool autoApplyRules = true;
    bool startMinimized = false;
    bool excludeFromCapture = true;
    bool floatingPillVisible = true;
    int floatingPillX = -1;
    int floatingPillY = -1;
    bool tourCompleted = false;

    // Crash/unclean-shutdown recovery flag persisted immediately on hide
    bool desktopIconsHidden = false;

    HotkeyConfig hotkeys;
    std::vector<VeilProfile> profiles;

    VeilProfile& ActiveProfile();
    const VeilProfile& ActiveProfile() const;
    bool SelectProfile(std::string_view idOrName);
};

VeilConfig CreateDefaultConfig();
void ValidateAndClampConfig(VeilConfig& cfg);

JsonValue ConfigToJson(const VeilConfig& cfg);
bool JsonToConfig(const JsonValue& root, VeilConfig& out);

std::wstring GetDefaultConfigPath();
bool LoadConfig(VeilConfig& out, const std::wstring& path = {});
bool SaveConfig(const VeilConfig& cfg, const std::wstring& path = {});

} // namespace veil
