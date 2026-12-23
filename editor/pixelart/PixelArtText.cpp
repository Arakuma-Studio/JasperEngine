// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "pixelart/PixelArtText.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

using Json = nlohmann::json;

namespace jasperengine::editor::pixelart {

namespace pixelarttext {

    // "upscaleMode", "min_filter" -> "Upscale Mode", "Min Filter"
    std::string words(const std::string& text){
        std::string out;
        for (size_t i = 0; i < text.size(); i++){
            const char c = text[i];
            if (c == '_' || c == ' '){
                if (!out.empty() && out.back() != ' ') out += ' ';
                continue;
            }
            const bool upper = std::isupper((unsigned char)c) != 0;
            if (upper && i > 0 && std::islower((unsigned char)text[i - 1])) out += ' ';
            out += out.empty() || out.back() == ' ' ? (char)std::toupper((unsigned char)c) : c;
        }
        return out;
    }

    // a value of an enum as the rules write it ("fit_width"), not a path, a sentence or a name
    bool isToken(const std::string& text){
        return !text.empty() && std::islower((unsigned char)text[0]) &&
               std::all_of(text.begin(), text.end(), [](unsigned char c){ return std::islower(c) || std::isdigit(c) || c == '_'; });
    }

    std::string numberText(const Json& value){
        if (value.is_number_integer() || value.is_number_unsigned()) return value.dump();
        char text[32];
        std::snprintf(text, sizeof(text), "%.3f", value.get<double>());
        std::string out = text;
        while (!out.empty() && out.back() == '0') out.pop_back();
        if (!out.empty() && out.back() == '.') out.pop_back();
        return out == "-0" ? "0" : out;
    }

    // the part of a change's target a person knows it by: "scenes/Main.scene#/Player" -> "Player"
    std::string targetName(const std::string& target){
        if (target == "project") return "Project Settings";
        const size_t slash = target.find_last_of('/');
        return slash == std::string::npos || slash + 1 == target.size() ? target : target.substr(slash + 1);
    }

    bool isHash(const Json& value){
        if (!value.is_string()) return false;
        const std::string& text = value.get_ref<const std::string&>();
        return text.size() >= 40 && std::all_of(text.begin(), text.end(), [](unsigned char c){ return std::isxdigit(c) != 0; });
    }

    void compare(const std::string& title, const Json& measured, const Json& expected, std::vector<std::string>& lines){
        if (measured == expected) return;
        if (measured.is_object() && expected.is_object()){
            for (auto it = expected.begin(); it != expected.end(); ++it){
                if (measured.contains(it.key())) compare(title + " " + fieldTitle(it.key()), measured[it.key()], it.value(), lines);
            }
            return;
        }
        lines.push_back(title + ": " + valueText(measured) + ", should be " + (expected.is_object() ? std::string("On") : valueText(expected)));
    }

}

std::string ruleTitle(const std::string& ruleId){
    static const std::map<std::string, std::string> titles = {
        {"mipmaps_compression", "Mipmaps and Compression"}, {"off_grid", "Off the Pixel Grid"},     {"font_antialiasing", "Font Antialiasing"},
        {"particles_grid", "Particles on the Grid"},        {"anti_aliasing", "Anti-aliasing"},     {"sprite_variants", "Sprite Shader Variants"},
        {"cleanup_outputs", "Cleanup Results"},             {"texel_size", "Pixel Size"},
    };
    const auto found = titles.find(ruleId);
    return found != titles.end() ? found->second : pixelarttext::words(ruleId);
}

std::string fieldTitle(const std::string& field){
    static const std::map<std::string, std::string> titles = {
        {"pixel_art.enabled", "Pixel Art Mode"},
        {"graphics.canvas", "Base Resolution"},
        {"graphics.canvas_width", "Base Resolution Width"},
        {"graphics.canvas_height", "Base Resolution Height"},
        {"graphics.scaling_mode", "Scaling Mode"},
        {"anchor", "Position"},
        {"fraction", "Off a whole pixel by"},
        {"camera_roll", "Camera Roll"},
        {"z", "Rotation Z"},
        {"sizes_px", "Particle Sizes (px)"},
        {"fxaa", "FXAA"},
        {"msaa_samples", "MSAA Samples"},
        {"vram_bytes", "Video Memory (bytes)"},
        {"partial_alpha_share", "Half-transparent Pixels"},
        {"kind", "Font Type"},
        {"pixels", "Pixels"},
        {"pixelperfectcamera", "Pixel Perfect Camera"},
    };
    if (const auto found = titles.find(field); found != titles.end()) return found->second;
    if (field.rfind("quality.device_tiers.", 0) == 0) {
        std::string tier = field.substr(std::string("quality.device_tiers.").size());
        std::replace(tier.begin(), tier.end(), '.', '_');
        return "Device Tier " + pixelarttext::words(tier);
    }
    // the last name says it: "submeshes[0].material.baseColorTexture.min_filter"
    const size_t dot = field.find_last_of('.');
    return dot == std::string::npos ? pixelarttext::words(field) : fieldTitle(field.substr(dot + 1));
}

std::string valueText(const Json& value){
    if (value.is_null()) return "None";
    if (value.is_boolean()) return value.get<bool>() ? "On" : "Off";
    if (value.is_number()) return pixelarttext::numberText(value);
    if (value.is_string()){
        const std::string& text = value.get_ref<const std::string&>();
        // Unity's names for the samplers
        static const std::map<std::string, std::string> filters = {
            {"nearest", "Point"}, {"linear", "Bilinear"}, {"nearest_mipmap_nearest", "Point with mipmaps"}, {"nearest_mipmap_linear", "Point with mipmaps"},
            {"linear_mipmap_nearest", "Bilinear with mipmaps"}, {"linear_mipmap_linear", "Trilinear"}};
        if (const auto found = filters.find(text); found != filters.end()) return found->second;
        if (text.empty()) return "None";
        // "integer or integer_expand"
        if (const size_t either = text.find(" or "); either != std::string::npos && pixelarttext::isToken(text.substr(0, either)))
            return valueText(text.substr(0, either)) + " or " + valueText(text.substr(either + 4));
        return pixelarttext::isToken(text) ? pixelarttext::words(text) : text;
    }
    std::string out;
    if (value.is_array()){
        for (const Json& item : value) out += (out.empty() ? "" : ", ") + valueText(item);
        return out.empty() ? "None" : out;
    }
    for (auto it = value.begin(); it != value.end(); ++it) out += (out.empty() ? "" : ", ") + fieldTitle(it.key()) + " " + valueText(it.value());
    return out.empty() ? "None" : out;
}

std::vector<std::string> differenceLines(const Finding& finding){
    std::vector<std::string> lines;
    const Json& measured = finding.measured;
    const Json& expected = finding.expected;
    if (!measured.is_object() || !expected.is_object()) return lines;
    // both filters alike read as one
    const bool oneFilter = measured.contains("min_filter") && measured.contains("mag_filter") && measured["min_filter"] == measured["mag_filter"] &&
                           expected.value("min_filter", Json()) == expected.value("mag_filter", Json());
    for (auto it = expected.begin(); it != expected.end(); ++it){
        if (!measured.contains(it.key())) continue;
        if (oneFilter && it.key() == "mag_filter") continue;
        pixelarttext::compare(oneFilter && it.key() == "min_filter" ? "Filter" : fieldTitle(it.key()), measured[it.key()], it.value(), lines);
    }
    // integer_scale: the screens whose pixels are scaled by a fraction
    if (measured.contains("screens") && measured["screens"].is_object()){
        for (auto it = measured["screens"].begin(); it != measured["screens"].end(); ++it){
            if (!it.value().is_object() || it.value().value("integer", true)) continue;
            lines.push_back("Scale on " + it.key() + ": " + valueText(it.value().value("scale", Json())) + ", should be a whole number");
        }
    }
    return lines;
}

std::string changeLine(const FixChange& change){
    const std::string start = pixelarttext::targetName(change.target) + ": " + fieldTitle(change.field) + ", ";
    // a file's content: its hash says nothing
    if (pixelarttext::isHash(change.from)) return start + valueText(change.to);
    if (change.from.is_null()) return start + "set to " + valueText(change.to);
    // a block of settings: only the ones that change
    if (change.from.is_object() && change.to.is_object()){
        std::string changed;
        const auto add = [&](const std::string& key){
            changed += (changed.empty() ? "" : "; ") + fieldTitle(key) + ", " + (change.from.contains(key) ? valueText(change.from[key]) : std::string("not set")) + " -> " +
                       (change.to.contains(key) ? valueText(change.to[key]) : std::string("not set"));
        };
        for (auto it = change.from.begin(); it != change.from.end(); ++it)
            if (!change.to.contains(it.key()) || change.to[it.key()] != it.value()) add(it.key());
        for (auto it = change.to.begin(); it != change.to.end(); ++it)
            if (!change.from.contains(it.key())) add(it.key());
        // the tier the setting is of; an import's settings are the file's own
        return (change.field.rfind("quality.device_tiers.", 0) == 0 ? start.substr(0, start.size() - 2) + ": " : pixelarttext::targetName(change.target) + ": ") + changed;
    }
    return start + valueText(change.from) + " -> " + valueText(change.to);
}

const char* verdictTitle(Verdict verdict){
    switch (verdict){
        case Verdict::Clean: return "Clean";
        case Verdict::Fixable: return "Can be fixed";
        case Verdict::NeedsPerson: default: return "Needs a person";
    }
}

}
