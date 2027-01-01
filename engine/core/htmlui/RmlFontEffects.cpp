// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "RmlFontEffects.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

using namespace jasperengine;

size_t RmlFontEffects::effectId(const Rml::FontEffect& effect){
    const size_t fingerprint = effect.GetFingerprint();
    return fingerprint ? fingerprint : (size_t)(uintptr_t)&effect;
}

size_t RmlFontEffects::bitmapId(const Rml::FontEffect& effect, Rml::Vector2i& offset){
    Rml::FontEffect::BitmapKey key;
    if (!effect.GetBitmapKey(key)){
        offset = Rml::Vector2i(0, 0);
        return effectId(effect);
    }
    offset = key.offset;
    // (apart from the fingerprints, which hash the effect's type and properties)
    return (size_t)((unsigned long long)key.shape * 0x9e3779b97f4a7c15ull + 0x5bd1e995ull);
}

Rml::FontGlyph RmlFontEffects::wrapCoverage(const unsigned char* coverage, int width, int height, int xoff, int yoff, int advance){
    Rml::FontGlyph glyph;
    glyph.bearing = Rml::Vector2i(xoff, -yoff);
    glyph.advance = advance;
    const bool sized = width > 0 && height > 0;
    glyph.bitmap_data = sized ? coverage : nullptr;
    glyph.bitmap_dimensions = sized ? Rml::Vector2i(width, height) : Rml::Vector2i(0, 0);
    glyph.color_format = Rml::ColorFormat::A8;
    return glyph;
}

bool RmlFontEffects::generate(const Rml::FontEffect& effect, const Rml::FontGlyph& glyph, Bitmap& out){
    Rml::Vector2i origin(0, 0);
    Rml::Vector2i dimensions = glyph.bitmap_dimensions;
    if (!effect.GetGlyphMetrics(origin, dimensions, glyph))
        return false;
    if (dimensions.x <= 0 || dimensions.y <= 0)
        return false;

    out.width = dimensions.x;
    out.height = dimensions.y;
    // the box RmlUi's FontFaceLayer gives the glyph: effect origin plus bearing, y down
    out.xoff = origin.x + glyph.bearing.x;
    out.yoff = origin.y - glyph.bearing.y;
    // the effects write every pixel they cover, the rest stays transparent
    out.rgba.assign((size_t)dimensions.x * (size_t)dimensions.y * 4, 0);
    effect.GenerateGlyphTexture(out.rgba.data(), dimensions, dimensions.x * 4, glyph);

    return true;
}

bool RmlFontEffects::offset(const Rml::FontEffect& effect, const Rml::FontGlyph& glyph, Rml::Vector2i& origin){
    origin = Rml::Vector2i(0, 0);
    Rml::Vector2i dimensions = glyph.bitmap_dimensions;
    return effect.GetGlyphMetrics(origin, dimensions, glyph);
}

float RmlFontEffects::boldStrength(int size){
    const float large = std::clamp(((float)size - 9.0f) / (36.0f - 9.0f), 0.0f, 1.0f);
    return (float)size * (1.0f / 24.0f + large * (1.0f / 32.0f - 1.0f / 24.0f));
}

int RmlFontEffects::boldSteps(float strength, float scale){
    return (strength > 0.0f) ? std::max(1, (int)std::lround(strength * scale * (float)boldStepsPerPixel)) : 0;
}

void RmlFontEffects::embolden(std::vector<unsigned char>& coverage, int& width, int& height, int& yoff, float strength){
    if (strength <= 0.0f || width <= 0 || height <= 0 || coverage.size() < (size_t)width * (size_t)height)
        return;

    const int whole = (int)std::floor(strength);
    const float part = strength - (float)whole;
    const int grow = whole + (part > 0.0f ? 1 : 0);
    // the most covered of the pixels up to `whole` away, and `part` of what one further away adds
    const auto spread = [part](unsigned char here, unsigned char beyond){
        return (beyond > here) ? (unsigned char)(here + (int)std::lround(part * (float)(beyond - here))) : here;
    };

    const int outWidth = width + grow;
    const int outHeight = height + grow;

    // separable max filter: right, then up. Input row y is output row y + grow.
    std::vector<unsigned char> wide((size_t)outWidth * (size_t)height, 0);
    for (int y = 0; y < height; y++){
        const unsigned char* src = &coverage[(size_t)y * (size_t)width];
        unsigned char* dst = &wide[(size_t)y * (size_t)outWidth];
        for (int x = 0; x < outWidth; x++){
            unsigned char value = 0;
            for (int k = std::max(0, x - width + 1); k <= std::min(whole, x); k++){
                value = std::max(value, src[x - k]);
            }
            const int further = x - grow;
            dst[x] = (grow > whole && further >= 0) ? spread(value, src[further]) : value;
        }
    }

    std::vector<unsigned char> out((size_t)outWidth * (size_t)outHeight, 0);
    for (int y = 0; y < outHeight; y++){
        // output row y takes input rows y - grow .. y - grow + whole at full strength (each spreads
        // up to `whole` rows above it), and a part of the row below those
        const int first = std::max(0, y - grow);
        const int last = std::min(height - 1, y - grow + whole);
        unsigned char* dst = &out[(size_t)y * (size_t)outWidth];
        for (int row = first; row <= last; row++){
            const unsigned char* src = &wide[(size_t)row * (size_t)outWidth];
            for (int x = 0; x < outWidth; x++){
                dst[x] = std::max(dst[x], src[x]);
            }
        }
        if (grow > whole && y < height){
            const unsigned char* src = &wide[(size_t)y * (size_t)outWidth];
            for (int x = 0; x < outWidth; x++){
                dst[x] = spread(dst[x], src[x]);
            }
        }
    }

    coverage.swap(out);
    width = outWidth;
    height = outHeight;
    yoff -= grow;
}
