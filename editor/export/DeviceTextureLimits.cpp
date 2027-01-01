// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "DeviceTextureLimits.h"

#include "json.hpp"
#include "util/FileUtils.h"
#include "util/StringUtils.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <system_error>

using namespace jasperengine;
namespace fs = std::filesystem;

namespace {

    // A document's JSON: the whole .vat or .gltf, or a .glb's first chunk; null when it does not
    // read (the build's other steps say so)
    nlohmann::json shippedJson(const fs::path& file, bool glb) {
        std::ifstream in(file, std::ios::binary);
        if (!glb) return nlohmann::json::parse(in, nullptr, false);
        unsigned char header[20] = {};
        if (!in.read(reinterpret_cast<char*>(header), sizeof(header)) || std::string(header, header + 4) != "glTF") return {};
        const uint32_t length = header[12] | header[13] << 8 | header[14] << 16 | static_cast<uint32_t>(header[15]) << 24;
        std::error_code ec;
        if (length > fs::file_size(file, ec) || ec) return {};
        std::string text(length, '\0');
        if (!in.read(text.data(), static_cast<std::streamsize>(length))) return {};
        return nlohmann::json::parse(text, nullptr, false);
    }

}

editor::AnimationTexturesOverLimit editor::animationTexturesOverLimit(const fs::path& shippedAssets, int limit,
                                                                      const std::function<std::string(const std::string&)>& sourceOf) {
    AnimationTexturesOverLimit found;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(shippedAssets, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string extension = StringUtils::toLowerAscii(it->path().extension().string());
        const bool vat = extension == ".vat", glb = extension == ".glb";
        std::error_code typeError;
        if ((!vat && !glb && extension != ".gltf") || !it->is_regular_file(typeError)) continue;
        const nlohmann::json document = shippedJson(it->path(), glb);
        if (!document.is_object()) continue;
        const std::string shipped = FileUtils::pathToGenericUtf8(it->path().lexically_relative(shippedAssets));
        const std::string source = sourceOf(shipped);
        const std::string& name = source.empty() ? shipped : source;
        if (vat) {
            const auto layout = document.find("layout");
            if (layout == document.end() || !layout->is_object()) continue;
            const auto side = [&](const char* key) {
                const auto value = layout->find(key);
                return value != layout->end() && value->is_number_integer() ? value->get<int64_t>() : 0;
            };
            if (std::max(side("width"), side("height")) > limit)
                found.vertexAnimations.push_back(name + " (" + std::to_string(side("width")) + " x " + std::to_string(side("height")) + ")");
            continue;
        }
        size_t joints = 0;
        if (const auto skins = document.find("skins"); skins != document.end() && skins->is_array())
            for (const nlohmann::json& skin : *skins)
                if (const auto list = skin.find("joints"); list != skin.end()) joints = std::max(joints, list->size());
        if (joints > static_cast<size_t>(limit)) found.skins.push_back(name + " (" + std::to_string(joints) + " joints)");
    }
    std::sort(found.vertexAnimations.begin(), found.vertexAnimations.end());
    std::sort(found.skins.begin(), found.skins.end());
    return found;
}
