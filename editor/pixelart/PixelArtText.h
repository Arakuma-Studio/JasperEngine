// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// A pixel art finding in words, for the Pixel Art Check window: the rules speak JSON (MCP and Copy
// Report hand it on as it is), a person reads "Filter: Bilinear, should be Point".

#include "pixelart/PixelArtCheck.h"

#include <string>
#include <vector>

namespace jasperengine::editor::pixelart {

    // "mipmaps_compression" -> "Mipmaps and Compression"
    std::string ruleTitle(const std::string& ruleId);
    // "min_filter", "pixelperfectcamera.upscaleMode" -> "Min Filter", "Upscale Mode"
    std::string fieldTitle(const std::string& field);
    // "On", "Point", "2, 0.5", "None"
    std::string valueText(const nlohmann::json& value);
    // what the finding measured beside what it should be, a line each; empty when its message says it all
    std::vector<std::string> differenceLines(const Finding& finding);
    // "Hero: Min Filter, Bilinear -> Point"
    std::string changeLine(const FixChange& change);
    // "Clean", "Can be fixed", "Needs a person"
    const char* verdictTitle(Verdict verdict);

}
