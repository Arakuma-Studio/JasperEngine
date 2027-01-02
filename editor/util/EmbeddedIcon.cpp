// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "EmbeddedIcon.h"

#include <utility>

using namespace jasperengine;
using namespace jasperengine::editor;

void EmbeddedIcon::set(std::string textureId, const unsigned char* data, unsigned int size) {
    id = std::move(textureId);
    png = data;
    bytes = size;
}

TextureRender* EmbeddedIcon::getRender() {
    if (png) {
        TextureData data;
        data.loadTextureFromMemory(const_cast<unsigned char*>(png), bytes);
        texture.setData(id, data);
        texture.setReleaseDataAfterLoad(true);
        texture.load();
        png = nullptr;
    }
    return texture.getRender();
}
