// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The GPUs a project measures its shaders for (docs/specs/S108-shader-cost.md Part C): project.yaml's shaderCost.gpus,
// the setting quality.shader_cost.gpus, the defaults, and the names a person, an agent or a phone gives a core.

#include "json.hpp"
#include "shadercost/TargetGpu.h"

#include <optional>
#include <string>
#include <vector>

namespace YAML { class Node; }

namespace jasperengine::editor::shadercost {

    inline constexpr size_t kMaxTargetGpus = 8;

    // What a project that sets nothing uses (R14)
    const std::vector<TargetGpu>& defaultTargetGpus();
    // `stored` (ProjectSettings::getShaderCostGpus), or the defaults when the project stores none
    const std::vector<TargetGpu>& effectiveTargetGpus(const std::vector<TargetGpu>& stored);
    // The list's main GPU; "" for an empty list
    std::string mainGpu(const std::vector<TargetGpu>& gpus);

    // ---- cores

    struct GpuCore {
        const char* name;
        const char* generation;          // "Bifrost" "Valhall" "Arm 5th Generation"
        int multiplyAddsPerCycle;        // 0: the width is not known (R10)
        int specialFunctionsPerCycle;
    };
    // The cores the editor knows without malioc (names validate offline), newest first
    const std::vector<GpuCore>& builtinCores();
    const GpuCore* findBuiltinCore(const std::string& name);
    // Its generation, or "Newer" for one malioc lists and the editor does not know yet
    std::string coreGeneration(const std::string& core);
    // builtinCores' names, then the ones of `installed` (malioc's own list) they lack
    std::vector<std::string> knownCores(const std::vector<std::string>& installed);

    // The core of `cores` a name means (R17), "" for none. Case, blanks, the shader core count and the vendor's
    // word order do not matter: "mali-g57", "Mali-G57 MC2", "Mali-G715-Immortalis MC11", "Mali-G1-Ultra MC12".
    std::string coreFromName(const std::string& name, const std::vector<std::string>& cores);
    // What a phone's driver calls its GPU (R46, R47): "Mali-G57 MC2", "Mali-G57 MC2 r0p1", a browser's
    // "ANGLE (ARM, Mali-G57 MC2, OpenGL ES 3.2)", "Adreno (TM) 740"
    struct PhoneGpu {
        bool mali = false;
        std::string core;      // of `cores`; "" with `why` for a Mali malioc cannot measure
        std::string why;
    };
    PhoneGpu phoneGpu(const std::string& name, const std::vector<std::string>& cores);
    // Add From Device: `gpus` with the core of the GPU `name` last, or nullopt and `error` why it cannot go in
    std::optional<std::vector<TargetGpu>> addPhoneGpu(const std::string& name, const std::vector<std::string>& cores,
                                                      const std::vector<TargetGpu>& gpus, std::string& error);
    // The `count` cores of `cores` spelled closest to `name`
    std::vector<std::string> closestCores(const std::string& name, const std::vector<std::string>& cores, size_t count = 3);
    // "\"Mali-G59\" is not a GPU malioc knows; the closest: Mali-G57, ..."
    std::string unknownCoreError(const std::string& name, const std::vector<std::string>& cores);

    // ---- the list, as set_project_settings and project.yaml hold it

    // [{core, main}], main only on the main one
    nlohmann::json toJson(const std::vector<TargetGpu>& gpus);
    // A list of 1 to 8 {core, main} or names. Names become cores of `cores`; one that is none of them is refused
    // with the closest, unless `current` already has it (a core malioc dropped stays, R18). None marked main: the
    // first. Two mains or two entries of one core are refused.
    bool fromJson(const nlohmann::json& value, const std::vector<std::string>& cores, const std::vector<TargetGpu>& current,
                  std::vector<TargetGpu>& gpus, std::string& error);

    YAML::Node encodeShaderCostSettings(const std::vector<TargetGpu>& gpus);
    // A list this editor cannot read gives an empty one: the defaults. Core names are kept as written.
    std::vector<TargetGpu> decodeShaderCostSettings(const YAML::Node& node);

}
