// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What a fragment stage reads, its vertex stage writes. An input whose output is declared but never
// written is undefined: most drivers read 0, and Mesa 25's llvmpipe read the varyings beside it wrong (#1620).
// An output counts as written when any store to it exists: one written on some paths only is not seen here.

#include "pool/ShaderPool.h"
#include "shader/ShaderVariantCompiler.h"

#include <gtest/gtest.h>

#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace StageInterfaceTest_cpp {

using namespace jasperengine;

namespace {

    // the locations of a SPIR-V module's inputs or outputs, with the names of those the code touches
    // (loads of an input, stores to an output, whole or by component), in any function
    struct StageInterface {
        std::set<uint32_t> declared;
        std::map<uint32_t, std::string> touched;
    };

    StageInterface readStageInterface(const ShaderStage& stage, bool inputs){
        constexpr uint32_t OP_NAME = 5, OP_VARIABLE = 59, OP_LOAD = 61, OP_STORE = 62, OP_ACCESS_CHAIN = 65,
                           OP_IN_BOUNDS_ACCESS_CHAIN = 66, OP_DECORATE = 71;
        constexpr uint32_t DECORATION_LOCATION = 30, STORAGE_INPUT = 1, STORAGE_OUTPUT = 3;
        std::vector<uint32_t> words(stage.bytecode.size / sizeof(uint32_t));
        std::memcpy(words.data(), stage.bytecode.data, words.size() * sizeof(uint32_t));

        StageInterface result;
        std::map<uint32_t, std::string> names;
        std::map<uint32_t, uint32_t> locations;   // variable or pointer into one -> location
        for (size_t at = 5; at < words.size();){
            const uint32_t op = words[at] & 0xffffu;
            const uint32_t count = words[at] >> 16;
            if (count == 0 || at + count > words.size()){
                ADD_FAILURE() << "not a SPIR-V module";
                return result;
            }
            const uint32_t* a = &words[at + 1];
            const auto touch = [&](uint32_t pointer){
                const auto found = locations.find(pointer);
                if (found != locations.end() && result.declared.count(found->second))
                    result.touched.emplace(found->second, names[pointer]);
            };
            if (op == OP_NAME){
                names[a[0]] = std::string(reinterpret_cast<const char*>(a + 1));
            }else if (op == OP_DECORATE && a[1] == DECORATION_LOCATION){
                locations[a[0]] = a[2];
            }else if (op == OP_VARIABLE && a[2] == (inputs ? STORAGE_INPUT : STORAGE_OUTPUT)){
                if (locations.count(a[1]))
                    result.declared.insert(locations[a[1]]);
            }else if (op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN){
                const auto found = locations.find(a[2]);
                if (found != locations.end()){
                    locations[a[1]] = found->second;
                    names[a[1]] = names[a[2]];
                }
            }else if (op == OP_LOAD && inputs){
                touch(a[2]);
            }else if (op == OP_STORE && !inputs){
                touch(a[0]);
            }
            at += count;
        }
        return result;
    }

}

TEST(StageInterface, TheVertexStageWritesWhatTheFragmentStageReads){
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no shader compiler";
    // terrains with and without textures (Uv1), holes, normals, light and a world
    const std::vector<std::string> variants = {
        "mesh_UltTer", "mesh_UltUv1Ter", "mesh_UltTerThl", "mesh_UltUv1TerThl", "mesh_UltTerThlTwd", "mesh_UltUv1TerThlTwd",
        "mesh_PucNorTer", "mesh_Uv1PucNorTer", "mesh_PucNorTerThl", "mesh_Uv1PucNorTerThl", "depth_TerThl", "gbuffer_NorTerThl",
        "points_TexVc4", "points_TexVc4Txr"};
    for (const std::string& variant : variants){
        SCOPED_TRACE(variant);
        ShaderKey key;
        ASSERT_TRUE(ShaderPool::parseShaderStr(variant, key));
        ShaderData data;
        std::string error, log;
        ASSERT_TRUE(ShaderVariantCompiler::compile(key, ShaderBackend::Vulkan, nullptr, data, &error, &log)) << error << "\n" << log;
        StageInterface written, read;
        for (const ShaderStage& stage : data.stages){
            ASSERT_TRUE(stage.bytecode.data);
            if (stage.type == ShaderStageType::VERTEX)
                written = readStageInterface(stage, false);
            else if (stage.type == ShaderStageType::FRAGMENT)
                read = readStageInterface(stage, true);
        }
        ASSERT_FALSE(read.touched.empty());
        for (const auto& [location, name] : read.touched)
            EXPECT_TRUE(written.touched.count(location)) << name << " (location " << location << ") is read and never written";
    }
}

}  // namespace StageInterfaceTest_cpp
