#include "core/manifest.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace veil {

namespace {

constexpr int kMaxJsonDepth = 64;

void AppendUtf8Codepoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

class JsonParser {
public:
    explicit JsonParser(std::string_view src) : src_(src) {}

    bool Parse(JsonValue& out, std::string* errOut) {
        SkipWs();
        if (!ParseValue(out, 0)) {
            if (errOut) *errOut = err_;
            return false;
        }
        SkipWs();
        if (pos_ != src_.size()) {
            SetErr("Unexpected trailing characters after JSON root");
            if (errOut) *errOut = err_;
            return false;
        }
        return true;
    }

private:
    std::string_view src_;
    size_t pos_ = 0;
    std::string err_;

    void SetErr(const char* msg) {
        if (err_.empty()) {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "%s at offset %zu", msg, pos_);
            err_ = buf;
        }
    }

    void SkipWs() noexcept {
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool ParseValue(JsonValue& out, int depth) {
        if (depth > kMaxJsonDepth) {
            SetErr("Maximum JSON nesting depth exceeded");
            return false;
        }
        SkipWs();
        if (pos_ >= src_.size()) {
            SetErr("Unexpected end of JSON input");
            return false;
        }
        char c = src_[pos_];
        if (c == '{') return ParseObject(out, depth + 1);
        if (c == '[') return ParseArray(out, depth + 1);
        if (c == '"') {
            std::string s;
            if (!ParseString(s)) return false;
            out = JsonValue::MakeString(std::move(s));
            return true;
        }
        if (c == 't') return ParseLiteral("true", JsonValue::MakeBool(true), out);
        if (c == 'f') return ParseLiteral("false", JsonValue::MakeBool(false), out);
        if (c == 'n') return ParseLiteral("null", JsonValue::MakeNull(), out);
        if (c == '-' || (c >= '0' && c <= '9')) return ParseNumber(out);

        SetErr("Invalid JSON token");
        return false;
    }

    bool ParseLiteral(std::string_view lit, JsonValue val, JsonValue& out) {
        if (src_.substr(pos_, lit.size()) != lit) {
            SetErr("Invalid JSON literal");
            return false;
        }
        pos_ += lit.size();
        out = std::move(val);
        return true;
    }

    bool ParseHex4(uint32_t& outHex) {
        if (pos_ + 4 > src_.size()) {
            SetErr("Truncated unicode escape");
            return false;
        }
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(10 + c - 'A');
            else {
                SetErr("Invalid hex digit in unicode escape");
                return false;
            }
        }
        outHex = v;
        return true;
    }

    bool ParseString(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            SetErr("Expected opening quote");
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            unsigned char uc = static_cast<unsigned char>(src_[pos_++]);
            if (uc == '"') return true;
            if (uc < 0x20u) {
                SetErr("Unescaped control character in string");
                return false;
            }
            if (uc != '\\') {
                out.push_back(static_cast<char>(uc));
                continue;
            }
            if (pos_ >= src_.size()) {
                SetErr("Truncated escape sequence");
                return false;
            }
            char esc = src_[pos_++];
            switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!ParseHex4(cp)) return false;
                    if (cp >= 0xD800u && cp <= 0xDBFFu) {
                        if (pos_ + 2 > src_.size() || src_[pos_] != '\\' || src_[pos_ + 1] != 'u') {
                            SetErr("Missing low surrogate pair");
                            return false;
                        }
                        pos_ += 2;
                        uint32_t low = 0;
                        if (!ParseHex4(low)) return false;
                        if (low < 0xDC00u || low > 0xDFFFu) {
                            SetErr("Invalid low surrogate pair");
                            return false;
                        }
                        cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                    } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                        SetErr("Unexpected lone low surrogate");
                        return false;
                    }
                    AppendUtf8Codepoint(out, cp);
                    break;
                }
                default:
                    SetErr("Unknown escape sequence");
                    return false;
            }
        }
        SetErr("Unterminated string literal");
        return false;
    }

    bool ParseNumber(JsonValue& out) {
        size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size()) {
            SetErr("Invalid number");
            return false;
        }
        if (src_[pos_] == '0') {
            ++pos_;
            if (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
                SetErr("Leading zero in JSON number");
                return false;
            }
        } else if (src_[pos_] >= '1' && src_[pos_] <= '9') {
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        } else {
            SetErr("Invalid number digits");
            return false;
        }
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
                SetErr("Invalid fractional number");
                return false;
            }
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
                SetErr("Invalid exponent in number");
                return false;
            }
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }

        std::string numStr(src_.substr(start, pos_ - start));
        char* endPtr = nullptr;
        double val = std::strtod(numStr.c_str(), &endPtr);
        if (endPtr != numStr.c_str() + numStr.size() || !std::isfinite(val)) {
            SetErr("Number out of range");
            return false;
        }
        out = JsonValue::MakeNumber(val);
        return true;
    }

    bool ParseArray(JsonValue& out, int depth) {
        ++pos_; // skip '['
        out = JsonValue::MakeArray();
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            JsonValue elem;
            if (!ParseValue(elem, depth)) return false;
            out.Push(std::move(elem));
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                return true;
            }
            SetErr("Expected ',' or ']' in array");
            return false;
        }
        SetErr("Unterminated array");
        return false;
    }

    bool ParseObject(JsonValue& out, int depth) {
        ++pos_; // skip '{'
        out = JsonValue::MakeObject();
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                SetErr("Expected ':' after object key");
                return false;
            }
            ++pos_;
            JsonValue val;
            if (!ParseValue(val, depth)) return false;
            out.Set(std::move(key), std::move(val));
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                return true;
            }
            SetErr("Expected ',' or '}' in object");
            return false;
        }
        SetErr("Unterminated object");
        return false;
    }
};

void AppendEscapedJsonString(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

void AppendIndent(std::string& out, int indent) {
    out.append(static_cast<size_t>(indent * 2), ' ');
}

void SerializeRec(const JsonValue& v, std::string& out, bool pretty, int indent) {
    switch (v.type) {
        case JsonValue::Type::Null:
            out += "null";
            break;
        case JsonValue::Type::Bool:
            out += v.boolVal ? "true" : "false";
            break;
        case JsonValue::Type::Number: {
            double n = std::isfinite(v.numVal) ? v.numVal : 0.0;
            double rounded = std::round(n);
            char buf[64];
            if (std::fabs(n - rounded) < 1e-9 && std::fabs(rounded) < 9e15) {
                std::snprintf(buf, sizeof(buf), "%.0f", rounded);
            } else {
                std::snprintf(buf, sizeof(buf), "%.4f", n);
                // Strip trailing fractional zeros
                char* dot = std::strchr(buf, '.');
                if (dot) {
                    size_t len = std::strlen(buf);
                    while (len > 0 && buf[len - 1] == '0') buf[--len] = '\0';
                    if (len > 0 && buf[len - 1] == '.') buf[--len] = '\0';
                }
            }
            out += buf;
            break;
        }
        case JsonValue::Type::String:
            AppendEscapedJsonString(out, v.strVal);
            break;
        case JsonValue::Type::Array: {
            out.push_back('[');
            if (!v.arrVal.empty()) {
                for (size_t i = 0; i < v.arrVal.size(); ++i) {
                    if (i > 0) out.push_back(',');
                    if (pretty) {
                        out.push_back('\n');
                        AppendIndent(out, indent + 1);
                    }
                    SerializeRec(v.arrVal[i], out, pretty, indent + 1);
                }
                if (pretty) {
                    out.push_back('\n');
                    AppendIndent(out, indent);
                }
            }
            out.push_back(']');
            break;
        }
        case JsonValue::Type::Object: {
            out.push_back('{');
            if (!v.objVal.empty()) {
                for (size_t i = 0; i < v.objVal.size(); ++i) {
                    if (i > 0) out.push_back(',');
                    if (pretty) {
                        out.push_back('\n');
                        AppendIndent(out, indent + 1);
                    }
                    AppendEscapedJsonString(out, v.objVal[i].first);
                    out += pretty ? ": " : ":";
                    SerializeRec(v.objVal[i].second, out, pretty, indent + 1);
                }
                if (pretty) {
                    out.push_back('\n');
                    AppendIndent(out, indent);
                }
            }
            out.push_back('}');
            break;
        }
    }
}

JsonValue StyleToJson(const StyleSettings& s) {
    JsonValue o = JsonValue::MakeObject();
    o.Set("style", JsonValue::MakeString(VeilStyleToString(s.style)));
    o.Set("primary_color", JsonValue::MakeString(FormatHexColor(s.primaryColor, false)));
    o.Set("accent_color", JsonValue::MakeString(FormatHexColor(s.accentColor, false)));
    o.Set("opacity", JsonValue::MakeNumber(s.opacity));
    o.Set("corner_radius", JsonValue::MakeNumber(s.cornerRadius));
    o.Set("show_badge", JsonValue::MakeBool(s.showBadge));
    o.Set("custom_label", JsonValue::MakeString(s.customLabel));
    o.Set("blur_behind", JsonValue::MakeBool(s.blurBehind));
    return o;
}

void StyleFromJson(const JsonValue* obj, StyleSettings& out) {
    if (!obj || obj->type != JsonValue::Type::Object) return;
    if (const auto* f = obj->Find("style"); f && f->type == JsonValue::Type::String) {
        out.style = VeilStyleFromString(f->strVal);
    }
    if (const auto* f = obj->Find("primary_color"); f && f->type == JsonValue::Type::String) {
        uint32_t c = 0;
        if (ParseHexColor(f->strVal, c)) out.primaryColor = c;
    }
    if (const auto* f = obj->Find("accent_color"); f && f->type == JsonValue::Type::String) {
        uint32_t c = 0;
        if (ParseHexColor(f->strVal, c)) out.accentColor = c;
    }
    if (const auto* f = obj->Find("opacity"); f && f->type == JsonValue::Type::Number) {
        out.opacity = static_cast<float>(f->numVal);
    }
    if (const auto* f = obj->Find("corner_radius"); f && f->type == JsonValue::Type::Number) {
        out.cornerRadius = static_cast<float>(f->numVal);
    }
    if (const auto* f = obj->Find("show_badge"); f && f->type == JsonValue::Type::Bool) {
        out.showBadge = f->boolVal;
    }
    if (const auto* f = obj->Find("custom_label"); f && f->type == JsonValue::Type::String) {
        out.customLabel = f->strVal;
    }
    if (const auto* f = obj->Find("blur_behind"); f && f->type == JsonValue::Type::Bool) {
        out.blurBehind = f->boolVal;
    }
}

} // namespace

bool ParseJson(std::string_view text, JsonValue& out, std::string* errorOut) {
    JsonParser parser(text);
    return parser.Parse(out, errorOut);
}

std::string SerializeJson(const JsonValue& val, bool pretty) {
    std::string out;
    out.reserve(1024);
    SerializeRec(val, out, pretty, 0);
    if (pretty) out.push_back('\n');
    return out;
}

const char* VeilStyleToString(VeilStyle style) noexcept {
    switch (style) {
        case VeilStyle::FrostedAcrylic:    return "frosted_acrylic";
        case VeilStyle::ObsidianVeil:      return "obsidian_veil";
        case VeilStyle::DiagonalHatchGrid: return "diagonal_hatch";
        case VeilStyle::MinimalSolid:      return "minimal_solid";
    }
    return "obsidian_veil";
}

VeilStyle VeilStyleFromString(std::string_view name) noexcept {
    std::string low = ToLowerAscii(name);
    if (low == "frosted_acrylic" || low == "frosted" || low == "acrylic") return VeilStyle::FrostedAcrylic;
    if (low == "diagonal_hatch" || low == "hatch" || low == "grid") return VeilStyle::DiagonalHatchGrid;
    if (low == "minimal_solid" || low == "solid" || low == "minimal") return VeilStyle::MinimalSolid;
    return VeilStyle::ObsidianVeil;
}

VeilProfile& VeilConfig::ActiveProfile() {
    for (auto& p : profiles) {
        if (p.id == activeProfileId) return p;
    }
    if (profiles.empty()) {
        *this = CreateDefaultConfig();
    }
    activeProfileId = profiles.front().id;
    return profiles.front();
}

const VeilProfile& VeilConfig::ActiveProfile() const {
    for (const auto& p : profiles) {
        if (p.id == activeProfileId) return p;
    }
    return profiles.front();
}

bool VeilConfig::SelectProfile(std::string_view idOrName) {
    std::string needle = ToLowerAscii(idOrName);
    for (const auto& p : profiles) {
        if (ToLowerAscii(p.id) == needle || ToLowerAscii(p.name) == needle) {
            activeProfileId = p.id;
            return true;
        }
    }
    return false;
}

VeilConfig CreateDefaultConfig() {
    VeilConfig cfg;
    cfg.configVersion = 1;
    cfg.language = "auto";
    cfg.uiScalePercent = 100;
    cfg.activeProfileId = "coding";
    cfg.autoApplyRules = true;
    cfg.startMinimized = false;
    cfg.excludeFromCapture = true;
    cfg.floatingPillVisible = true;
    cfg.floatingPillX = -1;
    cfg.floatingPillY = -1;
    cfg.tourCompleted = false;
    cfg.desktopIconsHidden = false;

    // Profile 1: Coding / Kodlama
    VeilProfile coding;
    coding.id = "coding";
    coding.name = "Kodlama";
    coding.style.style = VeilStyle::ObsidianVeil;
    coding.style.primaryColor = 0xFF0D121B;
    coding.style.accentColor = 0xFF5EA8FF;
    coding.style.opacity = 0.94f;
    coding.style.cornerRadius = 12.0f;
    coding.style.showBadge = true;
    coding.hideDesktopIcons = false;
    {
        AutoRule r1;
        r1.id = "rule_env";
        r1.name = "Env & Secrets";
        r1.enabled = true;
        r1.processPattern = "";
        r1.titlePattern = "*.env*";
        coding.rules.push_back(r1);

        AutoRule r2;
        r2.id = "rule_pw";
        r2.name = "Password Managers";
        r2.enabled = true;
        r2.processPattern = "*keepass*";
        r2.titlePattern = "";
        coding.rules.push_back(r2);

        AutoRule r3;
        r3.id = "rule_1pw";
        r3.name = "1Password / Bitwarden";
        r3.enabled = true;
        r3.processPattern = "*bitwarden*";
        r3.titlePattern = "";
        coding.rules.push_back(r3);
    }

    // Profile 2: Meeting / Toplantı
    VeilProfile meeting;
    meeting.id = "meeting";
    meeting.name = "Toplantı";
    meeting.style.style = VeilStyle::FrostedAcrylic;
    meeting.style.primaryColor = 0xFF101726;
    meeting.style.accentColor = 0xFF8B5CF6;
    meeting.style.opacity = 0.90f;
    meeting.style.cornerRadius = 14.0f;
    meeting.style.showBadge = true;
    meeting.hideDesktopIcons = true;
    {
        AutoRule r1;
        r1.id = "rule_chat";
        r1.name = "Discord / WhatsApp";
        r1.enabled = true;
        r1.processPattern = "Discord.exe";
        r1.titlePattern = "";
        meeting.rules.push_back(r1);

        AutoRule r2;
        r2.id = "rule_mail";
        r2.name = "Private Mail";
        r2.enabled = true;
        r2.processPattern = "";
        r2.titlePattern = "*WhatsApp*";
        meeting.rules.push_back(r2);
    }

    // Profile 3: OBS / Stream
    VeilProfile obs;
    obs.id = "obs";
    obs.name = "OBS / Yayın";
    obs.style.style = VeilStyle::DiagonalHatchGrid;
    obs.style.primaryColor = 0xFF0A0D14;
    obs.style.accentColor = 0xFF22C55E;
    obs.style.opacity = 0.96f;
    obs.style.cornerRadius = 10.0f;
    obs.style.showBadge = true;
    obs.hideDesktopIcons = true;
    {
        AutoRule r1;
        r1.id = "rule_bank";
        r1.name = "Banking & Auth";
        r1.enabled = true;
        r1.processPattern = "";
        r1.titlePattern = "*Authenticator*";
        obs.rules.push_back(r1);

        AutoRule r2;
        r2.id = "rule_tg";
        r2.name = "Telegram DMs";
        r2.enabled = true;
        r2.processPattern = "Telegram.exe";
        r2.titlePattern = "";
        obs.rules.push_back(r2);
    }

    cfg.profiles.push_back(std::move(coding));
    cfg.profiles.push_back(std::move(meeting));
    cfg.profiles.push_back(std::move(obs));
    return cfg;
}

void ValidateAndClampConfig(VeilConfig& cfg) {
    if (cfg.language != "auto" && cfg.language != "tr" && cfg.language != "en") {
        cfg.language = "auto";
    }
    cfg.uiScalePercent = ClampUiScalePercent(cfg.uiScalePercent);
    if (cfg.profiles.empty()) {
        VeilConfig def = CreateDefaultConfig();
        cfg.profiles = std::move(def.profiles);
    }
    bool foundActive = false;
    for (auto& p : cfg.profiles) {
        if (p.id.empty()) p.id = "profile";
        if (p.name.empty()) p.name = p.id;
        p.style.opacity = std::clamp(p.style.opacity, 0.15f, 1.0f);
        p.style.cornerRadius = std::clamp(p.style.cornerRadius, 0.0f, 32.0f);
        p.style.primaryColor |= 0xFF000000u;
        p.style.accentColor |= 0xFF000000u;
        for (auto& r : p.rules) {
            r.customOpacity = std::clamp(r.customOpacity, 0.15f, 1.0f);
            r.customColor |= 0xFF000000u;
        }
        for (auto& reg : p.regions) {
            reg.opacity = std::clamp(reg.opacity, 0.15f, 1.0f);
            reg.cornerRadius = std::clamp(reg.cornerRadius, 0.0f, 32.0f);
            reg.customColor |= 0xFF000000u;
            if (reg.bounds.right - reg.bounds.left < 80) reg.bounds.right = reg.bounds.left + 80;
            if (reg.bounds.bottom - reg.bounds.top < 60) reg.bounds.bottom = reg.bounds.top + 60;
        }
        if (p.id == cfg.activeProfileId) foundActive = true;
    }
    if (!foundActive) {
        cfg.activeProfileId = cfg.profiles.front().id;
    }
}

JsonValue ConfigToJson(const VeilConfig& cfg) {
    JsonValue root = JsonValue::MakeObject();
    root.Set("config_version", JsonValue::MakeInt(cfg.configVersion));
    root.Set("language", JsonValue::MakeString(cfg.language));
    root.Set("ui_scale_percent", JsonValue::MakeInt(cfg.uiScalePercent));
    root.Set("active_profile_id", JsonValue::MakeString(cfg.activeProfileId));
    root.Set("auto_apply_rules", JsonValue::MakeBool(cfg.autoApplyRules));
    root.Set("start_minimized", JsonValue::MakeBool(cfg.startMinimized));
    root.Set("exclude_from_capture", JsonValue::MakeBool(cfg.excludeFromCapture));
    root.Set("floating_pill_visible", JsonValue::MakeBool(cfg.floatingPillVisible));
    root.Set("floating_pill_x", JsonValue::MakeInt(cfg.floatingPillX));
    root.Set("floating_pill_y", JsonValue::MakeInt(cfg.floatingPillY));
    root.Set("tour_completed", JsonValue::MakeBool(cfg.tourCompleted));
    root.Set("desktop_icons_hidden", JsonValue::MakeBool(cfg.desktopIconsHidden));

    JsonValue hk = JsonValue::MakeObject();
    hk.Set("panic_toggle", JsonValue::MakeString(cfg.hotkeys.panicToggle));
    hk.Set("region_snip", JsonValue::MakeString(cfg.hotkeys.regionSnip));
    hk.Set("window_picker", JsonValue::MakeString(cfg.hotkeys.windowPicker));
    hk.Set("peek_hold", JsonValue::MakeString(cfg.hotkeys.peekHold));
    hk.Set("desktop_icons_toggle", JsonValue::MakeString(cfg.hotkeys.desktopIconsToggle));
    root.Set("hotkeys", std::move(hk));

    JsonValue profArr = JsonValue::MakeArray();
    for (const auto& p : cfg.profiles) {
        JsonValue po = JsonValue::MakeObject();
        po.Set("id", JsonValue::MakeString(p.id));
        po.Set("name", JsonValue::MakeString(p.name));
        po.Set("hide_desktop_icons", JsonValue::MakeBool(p.hideDesktopIcons));
        po.Set("style", StyleToJson(p.style));

        JsonValue rulesArr = JsonValue::MakeArray();
        for (const auto& r : p.rules) {
            JsonValue ro = JsonValue::MakeObject();
            ro.Set("id", JsonValue::MakeString(r.id));
            ro.Set("name", JsonValue::MakeString(r.name));
            ro.Set("enabled", JsonValue::MakeBool(r.enabled));
            ro.Set("process_pattern", JsonValue::MakeString(r.processPattern));
            ro.Set("title_pattern", JsonValue::MakeString(r.titlePattern));
            ro.Set("use_default_style", JsonValue::MakeBool(r.useDefaultStyle));
            ro.Set("style_override", JsonValue::MakeString(VeilStyleToString(r.styleOverride)));
            ro.Set("use_custom_color", JsonValue::MakeBool(r.useCustomColor));
            ro.Set("custom_color", JsonValue::MakeString(FormatHexColor(r.customColor, false)));
            ro.Set("use_custom_opacity", JsonValue::MakeBool(r.useCustomOpacity));
            ro.Set("custom_opacity", JsonValue::MakeNumber(r.customOpacity));
            rulesArr.Push(std::move(ro));
        }
        po.Set("rules", std::move(rulesArr));

        JsonValue regArr = JsonValue::MakeArray();
        for (const auto& reg : p.regions) {
            JsonValue ro = JsonValue::MakeObject();
            ro.Set("id", JsonValue::MakeString(reg.id));
            ro.Set("name", JsonValue::MakeString(reg.name));
            ro.Set("left", JsonValue::MakeInt(reg.bounds.left));
            ro.Set("top", JsonValue::MakeInt(reg.bounds.top));
            ro.Set("right", JsonValue::MakeInt(reg.bounds.right));
            ro.Set("bottom", JsonValue::MakeInt(reg.bounds.bottom));
            ro.Set("enabled", JsonValue::MakeBool(reg.enabled));
            ro.Set("click_through", JsonValue::MakeBool(reg.clickThrough));
            ro.Set("use_default_style", JsonValue::MakeBool(reg.useDefaultStyle));
            ro.Set("style", JsonValue::MakeString(VeilStyleToString(reg.style)));
            ro.Set("custom_color", JsonValue::MakeString(FormatHexColor(reg.customColor, false)));
            ro.Set("opacity", JsonValue::MakeNumber(reg.opacity));
            ro.Set("corner_radius", JsonValue::MakeNumber(reg.cornerRadius));
            regArr.Push(std::move(ro));
        }
        po.Set("regions", std::move(regArr));
        profArr.Push(std::move(po));
    }
    root.Set("profiles", std::move(profArr));
    return root;
}

bool JsonToConfig(const JsonValue& root, VeilConfig& out) {
    if (root.type != JsonValue::Type::Object) return false;
    VeilConfig cfg = CreateDefaultConfig();

    if (const auto* f = root.Find("config_version")) cfg.configVersion = f->AsInt(1);
    if (const auto* f = root.Find("language"); f && f->type == JsonValue::Type::String) cfg.language = f->strVal;
    if (const auto* f = root.Find("ui_scale_percent")) cfg.uiScalePercent = f->AsInt(100);
    if (const auto* f = root.Find("active_profile_id"); f && f->type == JsonValue::Type::String) {
        cfg.activeProfileId = f->strVal;
    }
    if (const auto* f = root.Find("auto_apply_rules")) cfg.autoApplyRules = f->AsBool(true);
    if (const auto* f = root.Find("start_minimized")) cfg.startMinimized = f->AsBool(false);
    if (const auto* f = root.Find("exclude_from_capture")) cfg.excludeFromCapture = f->AsBool(true);
    if (const auto* f = root.Find("floating_pill_visible")) cfg.floatingPillVisible = f->AsBool(true);
    if (const auto* f = root.Find("floating_pill_x")) cfg.floatingPillX = f->AsInt(-1);
    if (const auto* f = root.Find("floating_pill_y")) cfg.floatingPillY = f->AsInt(-1);
    if (const auto* f = root.Find("tour_completed")) cfg.tourCompleted = f->AsBool(false);
    if (const auto* f = root.Find("desktop_icons_hidden")) cfg.desktopIconsHidden = f->AsBool(false);

    if (const auto* hk = root.Find("hotkeys"); hk && hk->type == JsonValue::Type::Object) {
        if (const auto* f = hk->Find("panic_toggle"); f && f->type == JsonValue::Type::String) cfg.hotkeys.panicToggle = f->strVal;
        if (const auto* f = hk->Find("region_snip"); f && f->type == JsonValue::Type::String) cfg.hotkeys.regionSnip = f->strVal;
        if (const auto* f = hk->Find("window_picker"); f && f->type == JsonValue::Type::String) cfg.hotkeys.windowPicker = f->strVal;
        if (const auto* f = hk->Find("peek_hold"); f && f->type == JsonValue::Type::String) cfg.hotkeys.peekHold = f->strVal;
        if (const auto* f = hk->Find("desktop_icons_toggle"); f && f->type == JsonValue::Type::String) {
            cfg.hotkeys.desktopIconsToggle = f->strVal;
        }
    }

    if (const auto* pa = root.Find("profiles"); pa && pa->type == JsonValue::Type::Array && !pa->arrVal.empty()) {
        std::vector<VeilProfile> loadedProfiles;
        for (const auto& pv : pa->arrVal) {
            if (pv.type != JsonValue::Type::Object) continue;
            VeilProfile p;
            if (const auto* f = pv.Find("id"); f && f->type == JsonValue::Type::String) p.id = f->strVal;
            if (const auto* f = pv.Find("name"); f && f->type == JsonValue::Type::String) p.name = f->strVal;
            if (const auto* f = pv.Find("hide_desktop_icons")) p.hideDesktopIcons = f->AsBool(false);
            StyleFromJson(pv.Find("style"), p.style);

            if (const auto* ra = pv.Find("rules"); ra && ra->type == JsonValue::Type::Array) {
                for (const auto& rv : ra->arrVal) {
                    if (rv.type != JsonValue::Type::Object) continue;
                    AutoRule r;
                    if (const auto* f = rv.Find("id"); f && f->type == JsonValue::Type::String) r.id = f->strVal;
                    if (const auto* f = rv.Find("name"); f && f->type == JsonValue::Type::String) r.name = f->strVal;
                    if (const auto* f = rv.Find("enabled")) r.enabled = f->AsBool(true);
                    if (const auto* f = rv.Find("process_pattern"); f && f->type == JsonValue::Type::String) r.processPattern = f->strVal;
                    if (const auto* f = rv.Find("title_pattern"); f && f->type == JsonValue::Type::String) r.titlePattern = f->strVal;
                    if (const auto* f = rv.Find("use_default_style")) r.useDefaultStyle = f->AsBool(true);
                    if (const auto* f = rv.Find("style_override"); f && f->type == JsonValue::Type::String) {
                        r.styleOverride = VeilStyleFromString(f->strVal);
                    }
                    if (const auto* f = rv.Find("use_custom_color")) r.useCustomColor = f->AsBool(false);
                    if (const auto* f = rv.Find("custom_color"); f && f->type == JsonValue::Type::String) {
                        uint32_t c = 0;
                        if (ParseHexColor(f->strVal, c)) r.customColor = c;
                    }
                    if (const auto* f = rv.Find("use_custom_opacity")) r.useCustomOpacity = f->AsBool(false);
                    if (const auto* f = rv.Find("custom_opacity")) r.customOpacity = static_cast<float>(f->AsDouble(0.95));
                    p.rules.push_back(std::move(r));
                }
            }

            if (const auto* rega = pv.Find("regions"); rega && rega->type == JsonValue::Type::Array) {
                for (const auto& rv : rega->arrVal) {
                    if (rv.type != JsonValue::Type::Object) continue;
                    PinnedRegion reg;
                    if (const auto* f = rv.Find("id"); f && f->type == JsonValue::Type::String) reg.id = f->strVal;
                    if (const auto* f = rv.Find("name"); f && f->type == JsonValue::Type::String) reg.name = f->strVal;
                    if (const auto* f = rv.Find("left")) reg.bounds.left = f->AsInt(200);
                    if (const auto* f = rv.Find("top")) reg.bounds.top = f->AsInt(200);
                    if (const auto* f = rv.Find("right")) reg.bounds.right = f->AsInt(620);
                    if (const auto* f = rv.Find("bottom")) reg.bounds.bottom = f->AsInt(480);
                    if (const auto* f = rv.Find("enabled")) reg.enabled = f->AsBool(true);
                    if (const auto* f = rv.Find("click_through")) reg.clickThrough = f->AsBool(false);
                    if (const auto* f = rv.Find("use_default_style")) reg.useDefaultStyle = f->AsBool(true);
                    if (const auto* f = rv.Find("style"); f && f->type == JsonValue::Type::String) {
                        reg.style = VeilStyleFromString(f->strVal);
                    }
                    if (const auto* f = rv.Find("custom_color"); f && f->type == JsonValue::Type::String) {
                        uint32_t c = 0;
                        if (ParseHexColor(f->strVal, c)) reg.customColor = c;
                    }
                    if (const auto* f = rv.Find("opacity")) reg.opacity = static_cast<float>(f->AsDouble(0.95));
                    if (const auto* f = rv.Find("corner_radius")) reg.cornerRadius = static_cast<float>(f->AsDouble(12.0));
                    p.regions.push_back(std::move(reg));
                }
            }

            loadedProfiles.push_back(std::move(p));
        }
        if (!loadedProfiles.empty()) {
            cfg.profiles = std::move(loadedProfiles);
        }
    }

    ValidateAndClampConfig(cfg);
    out = std::move(cfg);
    return true;
}

std::wstring GetDefaultConfigPath() {
    return GetLocalAppDataVeilDir() + L"\\config.json";
}

bool LoadConfig(VeilConfig& out, const std::wstring& path) {
    std::wstring target = path.empty() ? GetDefaultConfigPath() : path;
    std::string raw;
    if (!ReadFileUtf8(target, raw)) {
        out = CreateDefaultConfig();
        return false;
    }
    JsonValue root;
    if (!ParseJson(raw, root)) {
        out = CreateDefaultConfig();
        return false;
    }
    if (!JsonToConfig(root, out)) {
        out = CreateDefaultConfig();
        return false;
    }
    return true;
}

bool SaveConfig(const VeilConfig& cfg, const std::wstring& path) {
    VeilConfig sanitized = cfg;
    ValidateAndClampConfig(sanitized);
    std::wstring target = path.empty() ? GetDefaultConfigPath() : path;
    std::string serialized = SerializeJson(ConfigToJson(sanitized), true);
    return WriteFileAtomicUtf8(target, serialized);
}

} // namespace veil
