// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The native library of an Android Compile build, made in the editor
// (docs/specs/S103-android-compile-in-editor.md R3-R5): per ABI, engine/CMakeLists.txt configured
// with the pinned NDK's android.toolchain.cmake and the arguments the Gradle template passes
// (engine/workspaces/androidstudio/cmake-args.txt, D2), linked on S102's engine library archive of
// that ABI or in the shared compile tree, then stripped as the Android Gradle plugin strips it.
// GameActivity and Swappy come as prefab packages (R4): CMake config files written here for their
// static libraries, which find_package(game-activity) and find_package(games-frame-pacing) read.

#include "toolchains/Toolchains.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace jasperengine::editor::androidnative {

    // the target's library, and the NDK's C++ runtime packaged beside it
    inline constexpr const char* LIBRARY = "libjasperengine-android.so";
    inline constexpr const char* CXX_SHARED = "libc++_shared.so";

    // What the native build runs, from the managed Android toolset (toolchains::android)
    struct NativeTools {
        std::filesystem::path ndk;
        std::filesystem::path toolchainFile;   // <ndk>/build/cmake/android.toolchain.cmake
        std::filesystem::path cmake;           // <sdk>/cmake/3.22.1/bin/cmake
        std::filesystem::path ninja;           // beside it
        std::filesystem::path llvmStrip;       // <ndk>/toolchains/llvm/prebuilt/<host>/bin/llvm-strip
        std::filesystem::path llvmObjcopy;
        std::filesystem::path sysrootLib;      // <ndk>/toolchains/llvm/prebuilt/<host>/sysroot/usr/lib
        std::string ndkRevision;               // source.properties' Pkg.Revision
        std::vector<std::string> missing;      // each file the toolset lacks
        bool ok() const { return missing.empty(); }
    };
    NativeTools nativeTools(const toolchains::AndroidToolset& toolset);

    // "aarch64-linux-android" for arm64-v8a, ... ("" for an ABI the NDK does not build)
    std::string abiTriple(const std::string& abi);
    // the NDK's libc++_shared.so of an ABI
    std::filesystem::path cxxShared(const NativeTools& tools, const std::string& abi);

    // engine/workspaces/androidstudio/cmake-args.txt: one argument per line, '#' comments
    std::vector<std::string> readCMakeArgs(const std::filesystem::path& file);

    struct Configure {
        std::string abi;
        unsigned int minSdk = 21;
        std::filesystem::path sourceDir;       // the compile tree (its CMakeLists.txt and project/)
        std::filesystem::path buildDir;
        bool development = false;              // Development Build: the Gradle debug variant's arguments
        std::string graphicBackend = "gles3";
        std::vector<std::string> sharedArgs;   // readCMakeArgs
        std::map<std::string, std::filesystem::path> packageDirs;   // find_package's <name>_DIR
        std::filesystem::path prebuiltEngine;  // S102 R7: the archive's directory ("" the shared tree)
        unsigned int jobs = 0;                 // a job pool for compiles and links (0: Ninja's default)
    };
    // the configure's argv (argv[0] the pinned CMake)
    std::vector<std::string> configureArguments(const NativeTools& tools, const Configure& configure);
    // what decides whether a build tree can be reused (CMake cannot change toolchains in place)
    std::string kitId(const NativeTools& tools, const Configure& configure);
    // the built library in a configured tree
    std::filesystem::path builtLibrary(const std::filesystem::path& buildDir);

    // R5: as the Android Gradle plugin's strip task (llvm-strip --strip-unneeded), so a repacked
    // library equals the one a Gradle build packages
    std::vector<std::string> stripArguments(const NativeTools& tools, const std::filesystem::path& input, const std::filesystem::path& output);
    // a release App Bundle's native debug metadata (debugSymbolLevel FULL): llvm-objcopy
    // --only-keep-debug into <lib>.dbg, packaged under BUNDLE-METADATA/
    std::vector<std::string> debugMetadataArguments(const NativeTools& tools, const std::filesystem::path& input,
                                                    const std::filesystem::path& output);
    // the BUNDLE-METADATA path of a library's debug metadata
    std::string debugMetadataPath(const std::string& abi, const std::string& library);

    // ---- prefab packages (R4)

    // An AAR's prefab/ folder (prefab.json, modules/<module>/{include, libs/android.<abi>/})
    struct PrefabPackage {
        std::string name;                      // prefab.json's name: "game-activity"
        std::filesystem::path root;            // the prefab/ folder
    };
    // reads prefab.json; false + error when it is not a prefab folder
    bool readPrefabPackage(const std::filesystem::path& root, PrefabPackage& package, std::string& error);
    // <outDir>/<name>/<name>Config.cmake (and ConfigVersion) with one IMPORTED target per module
    // (<name>::<module>: STATIC for a .a, SHARED for a .so, INTERFACE for headers only) for the
    // ABI; packageDirs gets <name> -> its folder
    bool writePrefabConfig(const PrefabPackage& package, const std::string& abi, const std::filesystem::path& outDir,
                           std::map<std::string, std::filesystem::path>& packageDirs, std::string& error);

    // The AARs the Gradle template pins (app/build.gradle), whose prefab packages a build without
    // an engine library archive takes: name, Maven coordinate, sha256
    struct PinnedAar {
        const char* name;
        const char* coordinate;
        const char* sha256;
    };
    const std::vector<PinnedAar>& pinnedAars();
    // Google's Maven URL of a coordinate's .aar
    std::string mavenAarUrl(const std::string& coordinate);
    // an engine library archive's prefab packages (prefab/<name>/prefab.json, S103 R4), empty when it has none
    std::vector<PrefabPackage> archivePrefabPackages(const std::filesystem::path& archiveDir);

}
