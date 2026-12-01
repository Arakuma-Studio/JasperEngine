// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// VFX R21, R22, R85, R86 (the loading half of AC33): every built-in Layer Preset, Surface Style,
// element gradient and Color Scheme under editor/resources/vfx is valid data. A preset's layer reads
// through VfxCodec::layerFromJson with no issue (no unknown key, no value of the wrong kind, none
// out of range), its inline emitter reads through ParticleEffectCodec and compiles in Analytic mode
// with no error, a style's values read as Surface fields of both a Ribbon and a Mesh, and a
// gradient reads through CurveJson.

#include "math/Curve.h"
#include "math/CurveJson.h"
#include "particles/ParticleCompiler.h"
#include "particles/ParticleEffect.h"
#include "particles/ParticleEffectCodec.h"
#include "vfx/VfxCodec.h"
#include "vfx/VfxDocument.h"
#include "vfx/VfxLayerFields.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace VfxContentTest_cpp {

namespace fs = std::filesystem;
namespace vx = jasperengine::vfx;
namespace px = jasperengine::particles;
namespace cj = jasperengine::curvejson;
using VfxContentJson = nlohmann::ordered_json;

namespace {

    fs::path vfxContentDir(const char* kind){
        return fs::path(JASPER_TEST_REPO_DIR) / "editor" / "resources" / "vfx" / kind;
    }

    // the folder's .json files by slug (the file stem)
    std::vector<fs::path> vfxContentFiles(const char* kind){
        std::vector<fs::path> files;
        std::error_code error;
        for (const fs::directory_entry& entry : fs::directory_iterator(vfxContentDir(kind), error)){
            if (entry.path().extension() == ".json")
                files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        return files;
    }

    std::set<std::string> vfxContentSlugs(const std::vector<fs::path>& files){
        std::set<std::string> slugs;
        for (const fs::path& file : files)
            slugs.insert(file.stem().string());
        return slugs;
    }

    VfxContentJson vfxContentRead(const fs::path& path){
        std::ifstream in(path, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return VfxContentJson::parse(text, nullptr, false);
    }

    std::string vfxContentDescribe(const std::vector<vx::Issue>& issues){
        std::string text;
        for (const vx::Issue& i : issues)
            text += std::string(i.error ? "error " : "warning ") + i.code + " at " + i.path + ": " + i.message + "\n";
        return text;
    }

    std::string vfxContentDescribe(const std::vector<px::Diagnostic>& diagnostics){
        std::string text;
        for (const px::Diagnostic& d : diagnostics)
            text += std::string(d.severity == px::Diagnostic::Severity::Error ? "error " : "warning ") + d.code + " at " + d.path + ": " +
                    d.message + "\n";
        return text;
    }

    // the library envelope every entry carries: format, version 1, "<family>/<slug>", both names,
    // tags and provenance (AC34's members)
    void vfxContentExpectEnvelope(const VfxContentJson& j, const char* format, const std::string& slug){
        ASSERT_TRUE(j.is_object());
        EXPECT_EQ(j.value("format", std::string()), format);
        EXPECT_EQ(j.value("version", 0), 1);
        const std::string id = j.value("id", std::string());
        ASSERT_GT(id.size(), slug.size() + 1) << id;
        EXPECT_EQ(id.substr(id.size() - slug.size() - 1), "/" + slug);
        ASSERT_TRUE(j.contains("name") && j["name"].is_object());
        EXPECT_FALSE(j["name"].value("en", std::string()).empty());
        EXPECT_FALSE(j["name"].value("ja", std::string()).empty());
        ASSERT_TRUE(j.contains("tags") && j["tags"].is_array());
        EXPECT_FALSE(j["tags"].empty());
        ASSERT_TRUE(j.contains("provenance") && j["provenance"].is_object());
        const std::string source = j["provenance"].value("source", std::string());
        EXPECT_TRUE(source == "vfx.lab" || source == "original") << source;
    }

    void vfxContentExpectEmitter(const vx::Layer& layer){
        ASSERT_TRUE(layer.inlineEmitter.is_object()) << "a built-in particle preset carries its emitter inline";
        EXPECT_FALSE(vx::tokenOf(layer, "colorRole").empty()) << "the host effect's gradient colours it";

        px::ParticleEffectDocument document;
        std::vector<px::Diagnostic> read;
        EXPECT_TRUE(px::ParticleEffectCodec::fromJson(layer.inlineEmitter, document, read)) << vfxContentDescribe(read);
        for (const px::Diagnostic& d : read){
            EXPECT_FALSE(d.unknownKey) << d.path;
            EXPECT_TRUE(d.severity != px::Diagnostic::Severity::Error) << d.path << ": " << d.message;
        }
        // Analytic, so the layer scrubs exactly (the simulated_layer check stays quiet)
        EXPECT_TRUE(document.simulationMode == px::SimulationMode::Analytic);

        const std::shared_ptr<px::CompiledEffect> effect = px::ParticleCompiler::compile(document);
        ASSERT_TRUE(effect);
        EXPECT_TRUE(effect->valid) << vfxContentDescribe(effect->diagnostics);
        for (const px::Diagnostic& d : effect->diagnostics)
            EXPECT_TRUE(d.severity != px::Diagnostic::Severity::Error) << d.path << ": " << d.message;
    }

}

TEST(VfxContent, LayerPresetsReadWithoutIssues){
    const std::vector<fs::path> files = vfxContentFiles("layer-presets");
    const std::set<std::string> expected = {
        "shockwave", "pulse_ring", "spike_burst", "core_flash", "ground_seal", "ground_decal", "fire_column", "shell",
        "spark_burst", "glints", "smoke_puff", "debris", "orbiters", "converge", "blade", "edge_line", "helix_threads",
        "lightning", "hit_flash", "tremor", "impact_frame", "focus_lines", "speed_lines", "screentone", "sfx_text"};
    EXPECT_EQ(vfxContentSlugs(files), expected);

    size_t particles = 0;
    for (const fs::path& file : files){
        const std::string slug = file.stem().string();
        SCOPED_TRACE(slug);
        const VfxContentJson j = vfxContentRead(file);
        ASSERT_FALSE(j.is_discarded()) << "not JSON";
        vfxContentExpectEnvelope(j, "jasperengine.vfxlayerpreset", slug);
        ASSERT_TRUE(j.contains("layer"));

        vx::Layer layer;
        std::vector<vx::Issue> issues;
        ASSERT_TRUE(vx::VfxCodec::layerFromJson(j["layer"], slug, layer, issues, "layer")) << vfxContentDescribe(issues);
        EXPECT_TRUE(issues.empty()) << vfxContentDescribe(issues);
        EXPECT_TRUE(layer.known());
        EXPECT_FALSE(layer.name.empty());

        if (layer.type == vx::LayerType::Particles){
            particles++;
            vfxContentExpectEmitter(layer);
        }
    }
    EXPECT_EQ(particles, 6u);
}

TEST(VfxContent, SurfaceStylesAreSurfaceFields){
    const std::vector<fs::path> files = vfxContentFiles("surface-styles");
    const std::set<std::string> expected = {"toon_fire", "plasma", "electric", "smoke", "water", "speed_lines", "crystal",
                                            "halftone", "solid_paint", "hot_glow"};
    EXPECT_EQ(vfxContentSlugs(files), expected);

    for (const fs::path& file : files){
        const std::string slug = file.stem().string();
        SCOPED_TRACE(slug);
        const VfxContentJson j = vfxContentRead(file);
        ASSERT_FALSE(j.is_discarded()) << "not JSON";
        vfxContentExpectEnvelope(j, "jasperengine.vfxsurfacestyle", slug);
        ASSERT_TRUE(j.contains("values") && j["values"].is_object());
        ASSERT_TRUE(j.contains("keepsGradient") && j["keepsGradient"].is_boolean());
        const VfxContentJson& values = j["values"];
        EXPECT_FALSE(values.empty());
        // R22: the last three keep the layer's gradient, the others bring theirs
        EXPECT_EQ(j["keepsGradient"].get<bool>(), !values.contains("gradient"));
        EXPECT_EQ(j["keepsGradient"].get<bool>(), slug == "halftone" || slug == "solid_paint" || slug == "hot_glow");

        for (vx::LayerType type : {vx::LayerType::Ribbon, vx::LayerType::Mesh}){
            SCOPED_TRACE(vx::layerTypeKey(type));
            for (auto it = values.begin(); it != values.end(); ++it){
                const vx::FieldDesc* field = vx::findField(type, it.key());
                ASSERT_NE(field, nullptr) << it.key();
                EXPECT_EQ(std::string(field->group), "Surface") << it.key();
            }
            VfxContentJson layerJson = values;
            layerJson["type"] = vx::layerTypeKey(type);
            vx::Layer layer;
            std::vector<vx::Issue> issues;
            ASSERT_TRUE(vx::VfxCodec::layerFromJson(layerJson, slug, layer, issues, "values"));
            EXPECT_TRUE(issues.empty()) << vfxContentDescribe(issues);
        }
    }
}

TEST(VfxContent, ElementGradientsParse){
    const std::vector<fs::path> files = vfxContentFiles("gradients");
    const std::set<std::string> expected = {"fire", "ice", "holy", "arcane", "electric", "teal", "toxic", "water", "blood",
                                            "smoke", "dust", "white"};
    EXPECT_EQ(vfxContentSlugs(files), expected);

    for (const fs::path& file : files){
        const std::string slug = file.stem().string();
        SCOPED_TRACE(slug);
        const VfxContentJson j = vfxContentRead(file);
        ASSERT_FALSE(j.is_discarded()) << "not JSON";
        vfxContentExpectEnvelope(j, "jasperengine.vfxgradient", slug);
        ASSERT_TRUE(j.contains("gradient"));

        jasperengine::Gradient gradient;
        std::vector<cj::Issue> issues;
        EXPECT_TRUE(cj::gradientFromJson(j["gradient"], gradient, issues));
        for (const cj::Issue& issue : issues)
            ADD_FAILURE() << issue.path << ": " << issue.message;
        ASSERT_GE(gradient.colorKeys.size(), 2u);
        EXPECT_LE(gradient.colorKeys.size(), 5u);
        // stops placed explicitly over the whole ramp
        EXPECT_EQ(gradient.colorKeys.front().time, 0.0f);
        EXPECT_EQ(gradient.colorKeys.back().time, 1.0f);
    }
}

TEST(VfxContent, ColorSchemesAreHueAndSaturation){
    const std::vector<fs::path> files = vfxContentFiles("color-schemes");
    const std::set<std::string> expected = {"blood", "ember", "gold", "toxic", "jade", "frost", "azure", "arcane", "rose", "ash"};
    EXPECT_EQ(vfxContentSlugs(files), expected);

    for (const fs::path& file : files){
        const std::string slug = file.stem().string();
        SCOPED_TRACE(slug);
        const VfxContentJson j = vfxContentRead(file);
        ASSERT_FALSE(j.is_discarded()) << "not JSON";
        vfxContentExpectEnvelope(j, "jasperengine.vfxcolorscheme", slug);
        ASSERT_TRUE(j.contains("hue") && j["hue"].is_number());
        ASSERT_TRUE(j.contains("saturation") && j["saturation"].is_number());
        const double hue = j["hue"].get<double>();
        const double saturation = j["saturation"].get<double>();
        EXPECT_GE(hue, 0.0);
        EXPECT_LT(hue, 360.0);
        EXPECT_GE(saturation, 0.0);
        EXPECT_LE(saturation, 1.0);
    }
}

}
