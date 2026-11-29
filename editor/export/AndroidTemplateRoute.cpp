// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The template route of an Android Compile build (docs/specs/S103-android-compile-in-editor.md
// R7-R12): the project template Gradle builds once per Android dependency set, repacked with the
// native libraries runAndroidCompile built (androidLibraries) and the staged content (contentDir).

#include "Exporter.h"

using namespace jasperengine::editor;

bool Exporter::repackAndroidTemplate(const BuildMethodChoice& choice) {
    std::string reasons;
    for (const std::string& reason : choice.androidTemplateReasons) reasons += "\n  - " + reason;
    setError("This project's Android SDKs need the template route (S103 R8), which this editor build does not have:" + reasons);
    return false;
}
