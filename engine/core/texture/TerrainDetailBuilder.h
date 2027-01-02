// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef TERRAIN_DETAIL_BUILDER_H
#define TERRAIN_DETAIL_BUILDER_H

// T3 D1, R6, R16: the CPU half of the terrain's detail array: which slices a terrain has, their pixels
// and mips, and their cooked form. One sampler and one format serve every slice. The render system takes
// the result to the GPU; the exporter takes the same slices to its encoders.

#include "Export.h"
#include "component/TerrainComponent.h"
#include "jobs/Task.h"
#include "terrain/TerrainLayers.h"
#include "texture/TextureFormat.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace jasperengine::terraincore {

    // A Terrain has up to TERRAIN_MAX_LAYERS layers; a Voxel Volume's array has one per slot (T6 R50)
    inline constexpr int DETAIL_MAX_LAYERS = 16;

    struct DetailPlan {
        // what each slice is built from, in array order: the colours first (rounded up to whole blend
        // maps), then the normal and packed surface slices of the layers that have them
        std::vector<std::string> sliceKeys;
        int colorSlices = 0;
        // where a layer's normal and packed surface slices landed, -1 when it has none
        std::array<int, DETAIL_MAX_LAYERS> normalSlice;
        std::array<int, DETAIL_MAX_LAYERS> surfaceSlice;
        bool anySource = false;
    };

    // The key of a layer's source file: the loader parses an SVG's scale out of its suffix
    JASPERENGINE_API std::string detailSourceKey(const Texture& texture);
    // A layer's colour slice with the height it carries in alpha (R6) has a key of its own
    JASPERENGINE_API DetailPlan planDetailArray(const TerrainComponent& terrain);
    struct DetailPlanOptions {
        // false: no surface slices (a Voxel Volume's Low tier), the height still in its colour's alpha
        bool surfaceSlices = true;
        // a terrain's shader reaches all three layers of a blend map; a volume's reads only its slots
        bool wholeBlendMaps = true;
    };
    // The same over any layers, up to DETAIL_MAX_LAYERS (a Voxel Volume's slots, T6 R50)
    JASPERENGINE_API DetailPlan planDetailArray(std::span<const TerrainSurfaceLayer> layers, const DetailPlanOptions& options);

    struct DetailPixels {
        int width = 0, height = 0;
        int slices = 0;
        GpuTextureFormat format = GpuTextureFormat::RGBA8;
        // per level, the level of every slice one after the other
        std::vector<std::vector<uint8_t>> levels;
        std::vector<int> levelWidths;
        std::vector<int> levelHeights;
    };

    struct DetailBuildOptions {
        bool mipmapped = true;
        int maxSize = MAX_TERRAIN_DETAIL_SIZE;
        // what the device samples, for the cooked slices. The render thread reads it
        // (SystemRender::getTextureFormatSupport): a job has no right to the device's features
        TextureFormatSupport formats;
    };

    // The array's raw form: RGBA8. A PBR layer's colour slice keeps its RGB and their mips as a colour's
    // and takes the height map in its alpha, with mips of their own (R6); High ignores that alpha. False
    // when no source could be read.
    JASPERENGINE_API bool buildDetailPixels(const TerrainComponent& terrain, const DetailPlan& plan, const DetailBuildOptions& options, DetailPixels& out);
    JASPERENGINE_API bool buildDetailPixels(std::span<const TerrainSurfaceLayer> layers, const DetailPlan& plan, const DetailBuildOptions& options, DetailPixels& out);

    // The slices' top levels, RGBA8, as the exporter hands them to an encoder: the same rule per kind. It
    // holds one read of the layers' files, so the slices of an array do not each read them all again
    class JASPERENGINE_API DetailSliceBuilder {
    public:
        // reads every file the plan names, on any thread; the layers stay the caller's
        DetailSliceBuilder(std::span<const TerrainSurfaceLayer> layers, const DetailPlan& plan);
        ~DetailSliceBuilder();
        DetailSliceBuilder(const DetailSliceBuilder&) = delete;
        DetailSliceBuilder& operator=(const DetailSliceBuilder&) = delete;

        // The size the array takes, the largest of its files: 0 when none could be read
        int width() const;
        int height() const;
        // Every slice from now on at this size: the files are resized once
        void setSize(int width, int height);
        void buildTop(int slice, std::vector<uint8_t>& rgba) const;

    private:
        struct State;
        std::unique_ptr<State> state;
    };

    // What kind a slice is, which decides its mips and its cook: colour, normal or packed surface
    enum class DetailSliceKind : int { COLOR, NORMAL, SURFACE };
    JASPERENGINE_API DetailSliceKind detailSliceKind(const DetailPlan& plan, int slice);

    // R16: what each slice goes by when it is cooked (cookedSliceIndexKey). A colour no layer has a map for (a
    // layer with a Tint alone, the rest of the last blend map) is one white slice of the array's own, named
    // after its first map: a slice has the size of its array
    JASPERENGINE_API std::vector<std::string> cookedSliceKeys(const DetailPlan& plan);

    // R16: level sizes concatenated, all slices one format. Each entry is one slice's levels, top first
    struct CookedSlice {
        GpuTextureFormat format = GpuTextureFormat::RGBA8;
        int width = 0, height = 0;
        std::vector<std::vector<uint8_t>> levels;
    };
    // false, with the reason, when the slices do not share a format and a size
    JASPERENGINE_API bool concatenateCookedSlices(const std::vector<CookedSlice>& slices, int skipLevels, DetailPixels& out, std::string* error);

    // R16: the player's cooked array: every slice in the active family's index, loaded and concatenated,
    // skipping the top levels past maxSize. False when any slice is not cooked: the raw path builds it.
    // A device that lacks the format decodes every slice on the CPU, ending at RGBA8.
    JASPERENGINE_API bool loadCookedDetailArray(const DetailPlan& plan, const DetailBuildOptions& options, DetailPixels& out);

    // The cooked array, or else the raw one; false when no source could be read
    JASPERENGINE_API bool makeDetailArray(std::span<const TerrainSurfaceLayer> layers, const DetailPlan& plan, const DetailBuildOptions& options,
                                          DetailPixels& out);

    // makeDetailArray on a Background job: reading and decoding its files takes seconds on a
    // phone. The job holds what it reads, so it may outlive this; one that has not begun never runs then
    class JASPERENGINE_API DetailArrayLoad {
    public:
        // submits the job
        DetailArrayLoad(std::span<const TerrainSurfaceLayer> layers, const DetailPlan& plan, const DetailBuildOptions& options);
        ~DetailArrayLoad();
        DetailArrayLoad(const DetailArrayLoad&) = delete;
        DetailArrayLoad& operator=(const DetailArrayLoad&) = delete;

        bool isReady() const { return task.isReady(); }
        // makes it on this thread when the job has not begun
        void wait() const { task.wait(); }
        // the pixels, once, when ready; false when no source could be read
        bool take(DetailPixels& out);

    private:
        struct Work;
        std::shared_ptr<Work> work;
        jobs::TaskRef task;
        uint64_t progressId = 0;
    };

    // The key a cooked slice goes by in je-cooked/<family>/index.json: the slice key, in a namespace of its
    // own, which shared maps dedupe by
    JASPERENGINE_API std::string cookedSliceIndexKey(const std::string& sliceKey);

}

#endif // TERRAIN_DETAIL_BUILDER_H
