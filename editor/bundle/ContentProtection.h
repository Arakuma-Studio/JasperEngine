// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What Protect Content gives a build (docs/specs/content-bundles.md R50, R58, R59, R64): the level
// Build Settings and build_project name, and the one text that says what protection does and does
// not do. Every surface (Build Settings, Project Settings, the docs) quotes PROTECT_CONTENT_TEXT
// rather than its own wording, so no surface claims more than the others.

#include "ShippingTypes.h"

#include <string>

namespace jasperengine::editor {

    enum class ProtectionLevel {
        None,       // Protect Content off, or a Development Build
        Basic,      // a prebuilt player: the key's routine is the same in every game (R59)
        Stronger    // a Compile build: a key routine generated for this build (R59)
    };

    // R58, word for word where the editor shows it
    extern const char* const PROTECT_CONTENT_TEXT;

    // `method` is the one the build uses (Auto counts as Prebuilt: it is Auto's usual answer)
    ProtectionLevel protectionLevel(bool protectContent, bool developmentBuild, BuildMethod method);
    const char* protectionLevelName(ProtectionLevel level);    // "none", "basic", "stronger"
    const char* protectionLevelLabel(ProtectionLevel level);   // "None", "Basic", "Stronger"
    // What the level means for this build, one or two sentences; with Protect Content on, the
    // surfaces show PROTECT_CONTENT_TEXT after it
    std::string protectionLevelText(ProtectionLevel level, bool protectContent, bool developmentBuild);

}
