#include "overlay_protocol.hpp"
#include "desktop_interaction.hpp"
#include <charconv>
#include "wheel_model.hpp"
#include "wheel_ultralink.hpp"
#include <cmath>
#include <cstdlib>
namespace og {
std::string OverlayCommand::text(const char *key, const std::string &fallback) const {
    auto it = values.find(key);
    return it == values.end() ? fallback : it->second;
}
double OverlayCommand::number(const char *key, double fallback) const {
    auto it = values.find(key);
    if (it == values.end())
        return fallback;
    char *end{};
    auto v = strtod(it->second.c_str(), &end);
    return end == it->second.c_str() + it->second.size() && std::isfinite(v) ? v : fallback;
}
bool OverlayCommand::boolean(const char *key, bool fallback) const {
    auto it = values.find(key);
    return it == values.end() ? fallback : it->second == "true";
}
bool overlay_handle(const std::string &s, std::uint64_t &n) {
    auto r = std::from_chars(s.data(), s.data() + s.size(), n);
    return !s.empty() && r.ec == std::errc() && r.ptr == s.data() + s.size() && n != 0;
}
bool parse_overlay_command(const std::string &s, OverlayCommand &out, std::string &error) {
    out.values.clear();
    out.strings.clear();
    out.receivedTarget = false;
    out.receivedTick = 0;
    out.clickTarget = {};
    if (s.size() > 4096) {
        error = "Command too large";
        return false;
    }
    size_t p = 0;
    auto ws = [&] {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\r' || s[p] == '\t'))
            ++p;
    };
    auto quoted = [&](std::string &value, size_t limit=128) {
        if (p >= s.size() || s[p++] != '"')
            return false;
        while (p < s.size() && s[p] != '"') {
            if (s[p] == '\\' || static_cast<unsigned char>(s[p]) < 32)
                return false;
            value += s[p++];
            if (value.size() > limit)
                return false;
        }
        if (p >= s.size())
            return false;
        ++p;
        return true;
    };
    ws();
    if (p >= s.size() || s[p++] != '{') {
        error = "Expected object";
        return false;
    }
    ws();
    while (p < s.size() && s[p] != '}') {
        std::string key, value;
        if (!quoted(key) || key.empty()) {
            error = "Invalid key";
            return false;
        }
        ws();
        if (p >= s.size() || s[p++] != ':') {
            error = "Expected colon";
            return false;
        }
        ws();
        if (p < s.size() && s[p] == '"') {
            out.strings.insert(key);
            if (!quoted(value, key == "rgb" ? 576 : 128)) {
                error = "Invalid string";
                return false;
            }
        } else {
            auto start = p;
            while (p < s.size() && s[p] != ',' && s[p] != '}' && s[p] != ' ' && s[p] != '\r' &&
                   s[p] != '\t')
                ++p;
            value = s.substr(start, p - start);
            if (value != "true" && value != "false") {
                char *end{};
                auto v = strtod(value.c_str(), &end);
                if (value.empty() || end != value.c_str() + value.size() || !std::isfinite(v)) {
                    error = "Invalid scalar";
                    return false;
                }
            }
        }
        if (!out.values.emplace(key, value).second || out.values.size() > 48) {
            error = "Duplicate or excess keys";
            return false;
        }
        ws();
        if (p < s.size() && s[p] == ',') {
            ++p;
            ws();
            if (p >= s.size() || s[p] == '}') {
                error = "Trailing comma";
                return false;
            }
        } else
            break;
    }
    if (p >= s.size() || s[p++] != '}') {
        error = "Expected closing brace";
        return false;
    }
    ws();
    if (p != s.size()) {
        error = "Trailing content";
        return false;
    }
    auto op = out.text("op");
    if (out.values.count("uiToken") ||
        (op == "configure" && out.number("desktopMode", 0) == 2 && out.boolean("enabled"))) {
        const auto token = out.text("uiToken");
        bool valid = out.strings.count("uiToken") && token.size() == 36;
        for (size_t i = 0; valid && i < token.size(); ++i)
            valid = (i == 8 || i == 13 || i == 18 || i == 23) ? token[i] == '-' :
                    ((token[i] >= '0' && token[i] <= '9') || (token[i] >= 'a' && token[i] <= 'f') ||
                     (token[i] >= 'A' && token[i] <= 'F'));
        if (!valid) { error = "Invalid internal UI token"; return false; }
        if (op == "click") {
            for (auto key : {"session", "focusEpoch", "configRevision", "sourceRevision", "recenter"}) {
                const auto value = out.text(key);
                uint64_t identity{};
                const auto result = std::from_chars(value.data(), value.data() + value.size(), identity);
                if (!out.strings.count(key) || value.empty() || result.ec != std::errc() ||
                    result.ptr != value.data() + value.size() || value != std::to_string(identity)) {
                    error = "Invalid internal UI click identity"; return false;
                }
            }
        }
    }
    if (op != "frame" && op != "configure" && op != "clear" && op != "recenter" &&
        op != "shutdown" && op != "click" && op != "resume" && op != "precision" &&
        op != "wheelLights" && op != "wheelUltraLink" && op != "place" && op != "placementPreview" && op != "recenterShortcut") {
        error = "Unknown operation";
        return false;
    }
    if (op == "recenterShortcut") {
        DesktopShortcut shortcut;
        if (!out.strings.count("shortcut") || !desktop_shortcut(out.text("shortcut"), shortcut, true)) {
            error = "Invalid overlay recenter shortcut";
            return false;
        }
    }
    if (out.values.count("steeringInputToken")) {
        const auto token = out.number("steeringInputToken", -1);
        if (op != "configure" || out.strings.count("steeringInputToken") || !std::isfinite(token) ||
            token < 0 || token > 4294967295. || token != std::floor(token)) {
            error = "Invalid steering input token"; return false;
        }
    }
    if (op == "place" || op == "placementPreview") {
        const auto slot = out.number("slot", -1);
        const auto mode = out.text("mode");
        if (out.strings.count("slot") || slot < 0 || slot >= overlay_count || slot != std::floor(slot) ||
            (op == "place" && (!out.strings.count("mode") || (mode != "start" && mode != "freeze" && mode != "cancel" && mode != "reset")))) {
            error = "Invalid dashboard placement command";
            return false;
        }
        if (out.values.count("requestId")) {
            const auto id = out.number("requestId", -1);
            if (out.strings.count("requestId") || id < 1 || id > 9007199254740991. || id != std::floor(id)) {
                error = "Invalid dashboard placement request ID";
                return false;
            }
        }
    }
    if ((op=="configure" && out.values.count("wheelModel")) || op=="wheelLights" || op=="wheelUltraLink") {
        auto name=out.text("wheelModel");
        auto device=out.number("wheelDevice",-1);
        if(!wheel_model_id(name) || device<0 || device>wheel_names.size() || device!=std::floor(device) ||
           (wheel_kind(name) && device>0 && device!=wheel_kind(name))) {
            error="Invalid wheel source"; return false;
        }
        if (out.values.count("wheelAmbientLight")) {
            const auto strength = out.number("wheelAmbientLight", -1);
            if (out.strings.count("wheelAmbientLight") || strength < 0 || strength > 100) {
                error = "Invalid wheel lighting strength";
                return false;
            }
        }
        if(op=="wheelLights") {
            auto rgb=out.text("rgb");
            if(!out.strings.count("rgb") || (!rgb.empty() && rgb.size()!=6*wheel_pixel_count(unsigned(device))) ||
               rgb.find_first_not_of("0123456789abcdef")!=std::string::npos) {
                error="Invalid wheel LED frame"; return false;
            }
        }
    }
    if(out.values.count("wheelUltraLink")) {
        if(op!="configure" || out.text("wheelModel")!="artemis" || out.strings.count("wheelUltraLink") ||
           (out.text("wheelUltraLink")!="true" && out.text("wheelUltraLink")!="false")) {
            error="Invalid UltraLink configuration";return false;
        }
    }
    if(op=="wheelUltraLink") {
        const auto slot=out.number("slot",-1);
        if(out.values.size()!=41 || out.strings.count("slot") || slot<0 || slot>=15 || slot!=std::floor(slot) ||
           out.strings.count("wheelDevice") || out.text("wheelModel")!="artemis" || out.number("wheelDevice",-1)!=7 ||
           out.strings.count("available") || (out.text("available")!="true" && out.text("available")!="false")) {
            error="Invalid UltraLink source";return false;
        }
        for(unsigned ring=0;ring<3;ring++) {
            const auto suffix=std::to_string(ring);
            const auto enabled="enabled"+suffix, mode="mode"+suffix, count="count"+suffix;
            if(out.strings.count(enabled) || (out.text(enabled.c_str())!="true" && out.text(enabled.c_str())!="false")) {
                error="Invalid UltraLink encoder state";return false;
            }
            const auto m=out.number(mode.c_str(),-1), n=out.number(count.c_str(),-1);
            const auto active=out.boolean("available") && out.boolean(enabled.c_str());
            if(out.strings.count(mode) || out.strings.count(count) || m<0 || m>8 || n<0 || n>8 ||
               m!=std::floor(m) || n!=std::floor(n) ||
               (active && (m<1 || n<1 || m>n)) || (!active && (m!=0 || n!=0 || out.boolean(enabled.c_str())))) {
                error="Invalid UltraLink mode";return false;
            }
            std::string decoded;
            for(unsigned index=0;index<9;index++) {
                const auto key=index<8?"name"+suffix+std::to_string(index):"value"+suffix;
                if(!out.strings.count(key) || !wheel_ultralink_text(out.text(key.c_str()),decoded,index<8?64:32)) {
                    error="Invalid UltraLink text";return false;
                }
                if((!active || (index<8 && index>=unsigned(n))) && !decoded.empty()) {
                    error="Unexpected inactive UltraLink text";return false;
                }
            }
        }
    }
    const auto model = out.text("wheelModel");
    const bool driverSource = op == "configure" && out.strings.count("wheelModel") &&
        out.strings.count("sourceKind") && out.text("sourceKind") == "url" &&
        !wheel_driver_model(model).empty();
    for (auto key : {"driverEnabled", "driverTorso", "driverLegs"}) {
        if (!out.values.count(key)) continue;
        const auto value = out.text(key);
        if (!driverSource || out.strings.count(key) || (value != "true" && value != "false")) {
            error = "Invalid driver visibility";
            return false;
        }
    }
    for (auto key : {"driverGloveTheme", "driverSuitTheme"}) {
        if (!out.values.count(key)) continue;
        const auto value = out.number(key, -1);
        if (!driverSource || out.strings.count(key) || value < 0 || value > 4 || value != std::floor(value)) {
            error = "Invalid driver theme";
            return false;
        }
    }
    struct FitRange { const char* key; double low, high; };
    for (const auto bound : {FitRange{"driverSeatHeight", -.3, .3}, FitRange{"driverSeatDistance", -.3, .4},
         FitRange{"driverShoulderWidth", .75, 1.25}, FitRange{"driverTorsoLean", -20, 30},
         FitRange{"driverLegLength", .7, 1.15}, FitRange{"driverKneeHeight", -.15, .15}}) {
        if (!out.values.count(bound.key)) continue;
        const auto value = out.number(bound.key, bound.low - 1);
        if (!driverSource || out.strings.count(bound.key) || value < bound.low || value > bound.high) {
            error = "Invalid driver seating adjustment";
            return false;
        }
    }
    if (op == "precision") {
        const auto id = out.number("pressId", -1), slot = out.number("slot", -1);
        auto held = out.text("held");
        if (id < 1 || id > 9007199254740991. || id != std::floor(id) || slot < 0 || slot >= 15 || slot != std::floor(slot) || (held != "true" && held != "false") || out.strings.count("held") || out.strings.count("slot") || out.strings.count("pressId")) {
            error = "Invalid precision lease"; return false;
        }
    }
    return true;
}
} // namespace og
