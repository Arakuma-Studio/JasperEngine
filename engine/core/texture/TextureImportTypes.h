// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The names of a texture's import choices (spec S14 R1), apart from TexturePrepare.h, which works with them:
// the editor's import settings, which Project.h brings to its every reader, hold only these

#ifndef TEXTUREIMPORTTYPES_H
#define TEXTUREIMPORTTYPES_H

#include "Export.h"

#include <cstdint>
#include <string>

namespace jasperengine {

    // Unity's Texture Type, in the importer's names (spec S14 R1)
    enum class TextureImportType : uint8_t { Default, Normal, Sprite, UI, Lightmap, SingleChannel, HDR };
    enum class TextureAlphaSource : uint8_t { Input, FromGray, None };
    enum class TextureChannel : uint8_t { R, G, B, A, Luma };
    // the project's power-of-two strategy (Engine::getTextureStrategy), applied at cook time too
    enum class TextureSizeStrategy : uint8_t { None, Fit, Resize };

    JASPERENGINE_API const char* textureImportTypeName(TextureImportType type);   // "default", "single_channel"
    JASPERENGINE_API bool textureImportTypeFromName(const std::string& name, TextureImportType& type);

}

#endif // TEXTUREIMPORTTYPES_H
