// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "texture/Texture.h"

#include <string>

namespace jasperengine::editor {

    // A PNG embedded in the editor, drawn as an icon. It is decoded the first time it is drawn, and its
    // pixels go once they are on the GPU (1 MB for a 512 x 512 icon): a lost graphics device closes the
    // editor, so nothing uploads them again
    class EmbeddedIcon {
    public:
        // png stays valid while the editor runs (embedded data)
        void set(std::string textureId, const unsigned char* png, unsigned int bytes);

        TextureRender* getRender();

    private:
        std::string id;
        const unsigned char* png = nullptr;   // null once decoded
        unsigned int bytes = 0;
        Texture texture;
    };

}
