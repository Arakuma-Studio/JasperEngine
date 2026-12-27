// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What a texture load gave: apart from TextureDataPool.h, so that Texture.h, which nearly every source reads,
// does not bring the pool

#ifndef TEXTURELOADRESULT_H
#define TEXTURELOADRESULT_H

#include "Engine.h"
#include "texture/TextureData.h"

#include <array>
#include <memory>
#include <string>

namespace jasperengine{

    struct TextureLoadResult {
        std::string id;
        ResourceLoadState state = ResourceLoadState::NotStarted;
        std::string errorMessage;
        std::shared_ptr<std::array<TextureData, 6>> data = nullptr;

        TextureLoadResult() = default;

        explicit operator bool() const {
            return state == ResourceLoadState::Finished;
        }
    };

}

#endif // TEXTURELOADRESULT_H
