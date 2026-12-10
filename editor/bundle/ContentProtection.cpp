// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "bundle/ContentProtection.h"

namespace jasperengine::editor {

// R58: what protection does, what it does not, and what protects better. The anti-goal "the
// editor or the docs let a developer believe protected content cannot be taken" is the bar.
const char* const PROTECT_CONTENT_TEXT =
    "Protect Content encrypts what release builds and bundles ship and turns their Lua into bytecode, so taking the content "
    "needs reverse engineering instead of an unzip. It does not make taking it impossible: the key ships inside the game, so "
    "someone able to analyse the binary or to copy the game's memory while it runs can still take it. A Compile build hides "
    "the key better than a prebuilt one, and a bundle with its own key from your server better than both.";

ProtectionLevel protectionLevel(bool protectContent, bool developmentBuild, BuildMethod method) {
    if (!protectContent || developmentBuild) return ProtectionLevel::None;
    return method == BuildMethod::Compile ? ProtectionLevel::Stronger : ProtectionLevel::Basic;
}

const char* protectionLevelName(ProtectionLevel level) {
    switch (level) {
        case ProtectionLevel::Basic: return "basic";
        case ProtectionLevel::Stronger: return "stronger";
        case ProtectionLevel::None: break;
    }
    return "none";
}

const char* protectionLevelLabel(ProtectionLevel level) {
    switch (level) {
        case ProtectionLevel::Basic: return "Basic";
        case ProtectionLevel::Stronger: return "Stronger";
        case ProtectionLevel::None: break;
    }
    return "None";
}

std::string protectionLevelText(ProtectionLevel level, bool protectContent, bool developmentBuild) {
    switch (level) {
        case ProtectionLevel::Basic:
            return "The prebuilt player rebuilds the key with a routine every game shares: it stops tools that do not know the "
                   "engine, and someone who reads the engine's source can rebuild the key. Build Method Compile makes a routine "
                   "for each build.";
        case ProtectionLevel::Stronger:
            return "This compiled build rebuilds the key with a routine generated for this build alone, which has to be analysed "
                   "in this binary itself.";
        case ProtectionLevel::None: break;
    }
    if (protectContent && developmentBuild)
        return "A Development Build is never protected, so you can read what you ship; a release build gets the protection.";
    return "Anyone can unzip this build and read its scripts and assets. Project Settings > Player > Build > Protect Content "
           "encrypts them.";
}

}
