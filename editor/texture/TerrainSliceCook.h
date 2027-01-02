// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// T3 R16, D8: with Compress Terrain Layers on, an export cooks each terrain array slice as an ordinary 2D
// KTX2 through S14's encoders. Slices are fixed so all of an array share a format: desktop BC7, mobile ASTC
// 6x6, Android ETC2_RGBA8, web UASTC. Keyed by the slice key in je-cooked/<family>/index.json, so shared maps
// dedupe, and the player concatenates each level (terraincore::loadCookedDetailArray).

#include "TextureCookQueue.h"
#include "texture/TerrainDetailBuilder.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace jasperengine::editor {

    class Project;
    struct ModuleContent;

    // What one texture array of the build is made from: a Terrain's layers, or a Voxel Volume's slots
    struct TerrainLayerArray {
        std::string content;    // ModuleContent's label: "scene Main", "prefab enemies/Nest.prefab"
        std::string object;     // the GameObject's name
        bool volume = false;
        // false: in no content of this build (a bundle's scene while base cooks)
        bool ships = true;
        // the maps only, without the Textures' pixels and GPU handles
        std::vector<TerrainSurfaceLayer> layers;
        terraincore::DetailPlan plan;
    };

    // The arrays of every scene and prefab of the project, taken while the export has them all loaded
    struct TerrainLayerArrays {
        std::vector<TerrainLayerArray> arrays;
        // false: a scene or a prefab could not be read, so its layers are not known
        bool complete = true;

        void collect(const ModuleContent& content, bool ships);
    };

    struct TerrainSliceCook {
        // a layer source nothing else reads (asset-relative) -> the slices of every shipped array that reads it
        std::map<std::string, std::set<std::string>> replacements;
        // the arrays that ship as their source files, one sentence part each: "Hills in scene Main: why"
        std::vector<std::string> uncooked;
    };

    // The layer sources a script may load itself, by a name or a path it builds: no slice stands for those.
    // Asset-relative. `settings`: a Build Profile's (its Always Include), none: the project's. Main thread
    std::set<std::string> terrainSourcesOfScripts(const Project& project, const TerrainLayerArrays& arrays, const Project* settings = nullptr);

    // Any thread. Adds the slices of the arrays that ship to inputs, written as lossless PNGs under the project's
    // cache. Arrays that share a slice are all cooked at the size of the largest: a slice has one size, and the
    // player refuses an array of slices that differ. Nothing is taken out of inputs. False with error when a file
    // cannot be written. `settings`: a Build Profile's (Compress Terrain Layers), none: the project's
    bool gatherTerrainSliceInputs(Project& project, const TerrainLayerArrays& arrays, const std::set<std::string>& scriptSources,
                                  std::map<std::string, TextureCookInputs>& inputs, TerrainSliceCook& cook, std::string& error,
                                  const Project* settings = nullptr);

    // The rule an export leaves a layer source out by: every slice that replaces it is in `cooked`, the files
    // that ship cooked for each texture family of the build
    std::set<std::string> replacedTerrainSources(const TerrainSliceCook& cook, const std::set<std::string>& cooked);

}
