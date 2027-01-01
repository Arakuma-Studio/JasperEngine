// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#ifndef PLATFORMDEFAULTS_H
#define PLATFORMDEFAULTS_H

#include "Export.h"

namespace jasperengine {

    // What a quality setting nobody set is worth (Project Settings > Quality > Platform Defaults,
    // project.yaml `platformDefaults`): a value per platform, as projects from before the setting have
    // it, or one value everywhere (EqualDefaults.h), as new projects do. A value the project sets wins
    // in both.
    enum class PlatformDefaultsMode : int {
        PER_PLATFORM,
        EQUAL
    };

    class JASPERENGINE_API PlatformDefaults {
    public:
        // the project's: set by the editor and by an exported game's startup, PER_PLATFORM until then
        static void setMode(PlatformDefaultsMode mode);
        static PlatformDefaultsMode getMode();
        static bool isEqual() { return getMode() == PlatformDefaultsMode::EQUAL; }

        // "per_platform", "equal": as saved and as MCP takes them
        static const char* getName(PlatformDefaultsMode mode);
        static bool fromName(const char* name, PlatformDefaultsMode& mode);
    };

}

#endif // PLATFORMDEFAULTS_H
