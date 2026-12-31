// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "cook/TextureBorderCheck.h"

#include "players/ModuleUsage.h"
#include "registry/EntityRegistry.h"
#include "serialization/CookCodecs.h"
#include "serialization/RuntimeFields.h"
#include "texture/Texture.h"

using namespace jasperengine;

bool editor::cook::lacksClampToBorder(const std::string& platform) {
    return platform == "web" || platform == "android" || platform == "ios";
}

std::vector<std::string> editor::cook::clampToBorderUses(const ModuleScan& scan) {
    namespace rt = ::jasperengine::cook;
    std::vector<std::string> lines;
    for (const ModuleContent& content : scan.contents) {
        std::vector<std::string> names;
        for (Entity entity : content.entities) {
            if (!content.registry || !content.registry->isEntityCreated(entity)) continue;
            bool uses = false;
            for (const rt::ComponentTable& table : rt::componentTables()) {
                const void* component = table.body ? table.find(content.registry, entity) : nullptr;
                if (!component) continue;
                // (the visitor takes textures it may change; this one only reads them)
                rt::visitStructTextures(*table.body, const_cast<void*>(component), [&uses](Texture& texture) {
                    uses = uses || (!texture.empty() && (texture.getWrapU() == TextureWrap::CLAMP_TO_BORDER || texture.getWrapV() == TextureWrap::CLAMP_TO_BORDER));
                });
            }
            if (uses) names.push_back(content.registry->getEntityName(entity));
        }
        if (names.empty()) continue;
        std::string who;
        for (size_t i = 0; i < names.size() && i < 3; i++) who += (i ? ", " : "") + names[i];
        if (names.size() > 3) who += " and " + std::to_string(names.size() - 3) + " more";
        lines.push_back(content.label + ": a texture of " + who + " wraps with Clamp to Border, which browsers, Android and older iPhones draw as Clamp to "
                        "Edge. For the same picture everywhere, leave an empty border in the image and choose Clamp to Edge");
    }
    return lines;
}
