// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef IBLENVIRONMENT_H
#define IBLENVIRONMENT_H

#include "texture/TextureData.h"
#include "render/TextureRender.h"
#include "math/Vector3.h"
#include "jobs/Task.h"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>
#include <string>

namespace jasperengine{

    // Generates image based lighting (IBL) environment maps on CPU from a
    // LDR cubemap, following the maps used by glTF-Sample-Renderer:
    //  - lambertian (irradiance) cubemap, cosine convolved and divided by PI
    //  - GGX prefiltered cubemap, roughness mapped to mip levels
    class JASPERENGINE_API IBLEnvironment{
    public:
        static const int SPECULAR_BASE_SIZE = 128;
        static const int SPECULAR_MIPS = 8;     // 128,64,32,16,8,4,2,1 (shader ENV_GGX_LODS = SPECULAR_MIPS - 1)
        static const int IRRADIANCE_SIZE = 16;

        // the horizon ring of the height fog's Sky colour mode: the sky's mean linear colour from
        // 0 to 5 degrees above the horizon in HORIZON_AZIMUTHS sectors of the cubemap's own
        // azimuth (sector k centred on (sin a, 0, cos a), a = 2 pi k / HORIZON_AZIMUTHS)
        static const int HORIZON_AZIMUTHS = 16;
        typedef std::array<Vector3, HORIZON_AZIMUTHS> HorizonRing;

        // faces follow the cubemap convention: 0=+X, 1=-X, 2=+Y, 3=-Y, 4=+Z, 5=-Z
        // whether generate can read the faces on the CPU (a cook has no pixels but its CPU copy)
        static bool canGenerate(std::array<TextureData,6>& faces);
        static bool generate(const std::string& label, std::array<TextureData,6>& faces, TextureRender& irradianceMap, TextureRender& prefilteredMap,
                             HorizonRing* horizonRing = nullptr);

        // docs/specs/baked-probes-and-indirect.md R27: the GGX-prefiltered chain generate makes, of any
        // base size and level count (the texture cook's Convolution Type Specular): `levels` levels from
        // `baseSize` halving, level k at roughness k / (SPECULAR_MIPS - 1) (the shader reads lod roughness * ENV_GGX_LODS), sRGB RGBA8, the six faces of a
        // level one after the other; false when the faces cannot be read
        static bool prefilterSpecular(std::array<TextureData,6>& faces, int baseSize, int levels, std::vector<std::vector<uint8_t>>& out);
        // the six faces resampled to size^2 texels each in linear float RGB (the bake's sky,
        // docs/specs/baked-probes-and-indirect.md R4), face after face, rows top to bottom
        static bool linearFaces(std::array<TextureData,6>& faces, int size, std::vector<float>& out);
        // the direction of a face's texel, u and v in [-1, 1] (face 0=+X, 1=-X, 2=+Y, 3=-Y, 4=+Z, 5=-Z)
        static Vector3 faceDirection(int face, float u, float v);

    private:
        friend class IBLEnvironmentLoad;
        struct Maps;
        // a linear copy of the faces at the maps' size, all the rest is made of; false, logged, when one cannot be read
        static bool readFaces(const std::string& label, std::array<TextureData,6>& faces, Maps& maps);
        static void makeMaps(Maps& maps);       // no GPU and no faces: on any thread
        static bool createMaps(const std::string& label, const Maps& maps, TextureRender& irradianceMap, TextureRender& prefilteredMap);
    };

    // IBLEnvironment::generate with its convolutions, most of its time, on a Background job. The faces are read in the
    // constructor: their pixels may go after it. The job holds what it works on, so it may outlive this; one that
    // has not begun never runs then
    class JASPERENGINE_API IBLEnvironmentLoad{
    public:
        IBLEnvironmentLoad(const std::string& label, std::array<TextureData,6>& faces);
        ~IBLEnvironmentLoad();
        IBLEnvironmentLoad(const IBLEnvironmentLoad&) = delete;
        IBLEnvironmentLoad& operator=(const IBLEnvironmentLoad&) = delete;

        bool isReady() const{ return !maps || task.isReady(); }
        // a worker has it, or had it
        bool hasBegun() const{ return !maps || task.status() != jobs::TaskStatus::Pending; }
        // makes them on this thread when the job has not begun
        void wait() const{ if (maps) task.wait(); }
        // the textures, when ready; false when a face could not be read or a texture not be made
        bool create(TextureRender& irradianceMap, TextureRender& prefilteredMap, IBLEnvironment::HorizonRing& horizonRing);

    private:
        std::string label;
        std::shared_ptr<IBLEnvironment::Maps> maps;     // null when a face could not be read
        jobs::TaskRef task;
        uint64_t progressId = 0;
    };

}

#endif //IBLENVIRONMENT_H
