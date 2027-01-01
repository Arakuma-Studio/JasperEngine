// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderPreviewScene.h"

#include "Engine.h"
#include "Project.h"
#include "Scene.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "component/SkyboxComponent.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Mesh.h"
#include "object/environment/Fog.h"
#include "object/environment/Skybox.h"
#include "pool/ShaderPool.h"
#include "pool/TexturePool.h"
#include "render/FrameReadback.h"
#include "render/RenderUtil.h"
#include "shader/ShaderManifest.h"
#include "shadercost/ShaderCostTargets.h"
#include "subsystem/MeshSystem.h"
#include "texture/Framebuffer.h"
#include "texture/MaterialPbr.h"
#include "texture/TextureData.h"
#include "texture/TexturePrepare.h"
#include "util/Angle.h"
#include "util/CameraTextureLink.h"
#include "util/Fnv.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

namespace jasperengine::editor::shadercost {

namespace {

    constexpr float kPreviewPi = 3.14159265f;
    constexpr float kApart = 30.0f;
    constexpr int kTestTextureSize = 256;
    constexpr int kSkyFaceSize = 32;

    // MESH property bits (ShaderPool::getMeshProperties)
    constexpr uint64_t meshBit(int bit) { return uint64_t(1) << bit; }
    constexpr uint64_t kUnlitBit = meshBit(0), kUv1Bit = meshBit(1), kUv2Bit = meshBit(2), kLightsBit = meshBit(3), kShadowsBit = meshBit(4), kNormalsBit = meshBit(6),
                       kNormalMapBit = meshBit(7), kTangentsBit = meshBit(8), kColor3Bit = meshBit(9), kColor4Bit = meshBit(10), kTextureRectBit = meshBit(11),
                       kFogBit = meshBit(12), kEnvironmentBit = meshBit(19), kAlphaMaskBit = meshBit(24), kAlphaOpaqueBit = meshBit(25), kVertexLightsBit = meshBit(28),
                       kFourLightsBit = meshBit(29), kSixteenLightsBit = meshBit(30);

    // Smooth and sharp detail, every brightness and hue: what a cheaper formula gets wrong shows somewhere
    const std::vector<uint32_t>& testTexturePixels() {
        static const std::vector<uint32_t> pixels = []() {
            std::vector<uint32_t> out(static_cast<size_t>(kTestTextureSize) * kTestTextureSize);
            for (int y = 0; y < kTestTextureSize; y++) {
                for (int x = 0; x < kTestTextureSize; x++) {
                    const float u = static_cast<float>(x) / (kTestTextureSize - 1), v = static_cast<float>(y) / (kTestTextureSize - 1);
                    const bool square = ((x / 32) + (y / 32)) % 2 == 0;
                    const float wave = 0.5f + 0.5f * std::sin(u * 40.0f) * std::cos(v * 23.0f);
                    const float rgb[3] = {square ? u : wave, square ? v : 1.0f - u, square ? 1.0f - v * wave : v};
                    uint32_t pixel = 0xff000000u;
                    for (int c = 0; c < 3; c++) pixel |= static_cast<uint32_t>(std::lround(std::clamp(rgb[c], 0.0f, 1.0f) * 255.0f)) << (8 * c);
                    out[static_cast<size_t>(y) * kTestTextureSize + x] = pixel;
                }
            }
            return out;
        }();
        return pixels;
    }

    const std::vector<uint32_t>& testNormalPixels() {
        static const std::vector<uint32_t> pixels = []() {
            std::vector<uint32_t> out(static_cast<size_t>(kTestTextureSize) * kTestTextureSize);
            for (int y = 0; y < kTestTextureSize; y++) {
                for (int x = 0; x < kTestTextureSize; x++) {
                    const float a = 2.0f * kPreviewPi * x / kTestTextureSize, b = 2.0f * kPreviewPi * y / kTestTextureSize;
                    const Vector3 normal = Vector3(0.4f * std::sin(4.0f * a), 0.4f * std::cos(3.0f * b), 1.0f).normalized();
                    uint32_t pixel = 0xff000000u;
                    const float parts[3] = {normal.x, normal.y, normal.z};
                    for (int c = 0; c < 3; c++) pixel |= static_cast<uint32_t>(std::lround((parts[c] * 0.5f + 0.5f) * 255.0f)) << (8 * c);
                    out[static_cast<size_t>(y) * kTestTextureSize + x] = pixel;
                }
            }
            return out;
        }();
        return pixels;
    }

    // the pixels outlive every texture of them (a TextureData keeps the pointer)
    TextureData pixelData(const std::vector<uint32_t>& pixels, int size) {
        return TextureData(size, size, static_cast<unsigned int>(pixels.size() * 4), ColorFormat::RGBA, 4, const_cast<uint32_t*>(pixels.data()));
    }

    Texture testTexture() {
        return Texture("shadercost|test", pixelData(testTexturePixels(), kTestTextureSize));
    }

    // A sky that differs in every direction, so a reflection that turns the wrong way shows
    const std::array<std::vector<uint32_t>, 6>& skyFaces() {
        static const std::array<std::vector<uint32_t>, 6> faces = []() {
            constexpr uint32_t kColors[6] = {0xff4060c0u, 0xff30a050u, 0xfff0d8b0u, 0xff303848u, 0xffc08040u, 0xff9070d0u};
            std::array<std::vector<uint32_t>, 6> out;
            for (int face = 0; face < 6; face++) {
                out[face].resize(static_cast<size_t>(kSkyFaceSize) * kSkyFaceSize);
                for (int y = 0; y < kSkyFaceSize; y++) {
                    for (int x = 0; x < kSkyFaceSize; x++) {
                        const float shade = 0.4f + 0.6f * (0.5f * x + 0.5f * y) / (kSkyFaceSize - 1);
                        uint32_t pixel = 0xff000000u;
                        for (int c = 0; c < 3; c++) pixel |= static_cast<uint32_t>(static_cast<float>((kColors[face] >> (8 * c)) & 0xffu) * shade) << (8 * c);
                        out[face][static_cast<size_t>(y) * kSkyFaceSize + x] = pixel;
                    }
                }
            }
            return out;
        }();
        return faces;
    }

    struct PreviewVertex {
        Vector3 position, normal, tangent;
        Vector2 uv;
    };

    // The attributes the measured variant reads, and no other: the engine picks the variant by them
    void fillMesh(MeshSystem& system, MeshComponent& mesh, uint64_t bits, const std::vector<PreviewVertex>& vertices, const std::vector<uint16_t>& indices) {
        mesh.submeshes[0].primitiveType = PrimitiveType::TRIANGLES;
        mesh.numSubmeshes = 1;
        mesh.buffer.clearAll();
        mesh.buffer.addAttribute(AttributeType::POSITION, 3);
        const bool uv1 = true, uv2 = bits & kUv2Bit, normals = bits & (kNormalsBit | kLightsBit | kVertexLightsBit | kEnvironmentBit);
        const bool tangents = bits & kTangentsBit, color3 = bits & kColor3Bit, color4 = bits & kColor4Bit;
        if (uv1) mesh.buffer.addAttribute(AttributeType::TEXCOORD1, 2);
        if (uv2) mesh.buffer.addAttribute(AttributeType::TEXCOORD2, 2);
        if (normals) mesh.buffer.addAttribute(AttributeType::NORMAL, 3);
        if (tangents) mesh.buffer.addAttribute(AttributeType::TANGENT, 4);
        if (color3 || color4) mesh.buffer.addAttribute(AttributeType::COLOR, color4 ? 4 : 3);
        for (const PreviewVertex& vertex : vertices) {
            mesh.buffer.addVector3(AttributeType::POSITION, vertex.position);
            if (uv1) mesh.buffer.addVector2(AttributeType::TEXCOORD1, vertex.uv);
            if (uv2) mesh.buffer.addVector2(AttributeType::TEXCOORD2, Vector2(vertex.uv.y, 1.0f - vertex.uv.x));
            if (normals) mesh.buffer.addVector3(AttributeType::NORMAL, vertex.normal);
            if (tangents) mesh.buffer.addVector4(AttributeType::TANGENT, Vector4(vertex.tangent.x, vertex.tangent.y, vertex.tangent.z, 1.0f));
            // from white to a colour: a tint is a common thing to simplify
            // (u goes to 2 on the sphere, and a negative colour is a NaN once it is encoded)
            const Vector3 tint(1.0f - 0.3f * vertex.uv.x, 1.0f - 0.5f * vertex.uv.y, 0.4f + 0.3f * vertex.uv.x);
            if (color4) mesh.buffer.addVector4(AttributeType::COLOR, Vector4(tint.x, tint.y, tint.z, 1.0f));
            else if (color3) mesh.buffer.addVector3(AttributeType::COLOR, tint);
        }
        mesh.indices.clear();
        mesh.indices.setValues(0, mesh.indices.getAttribute(AttributeType::INDEX), static_cast<unsigned int>(indices.size()),
                               reinterpret_cast<char*>(const_cast<uint16_t*>(indices.data())), sizeof(uint16_t));
        if (bits & kTextureRectBit) mesh.submeshes[0].hasTextureRect = true;
        system.calculateMeshAABB(mesh);
        mesh.needReload = mesh.loaded;
    }

    void sphereGeometry(std::vector<PreviewVertex>& vertices, std::vector<uint16_t>& indices) {
        constexpr int kSlices = 64, kStacks = 32;
        for (int i = 0; i <= kStacks; i++) {
            const float latitude = kPreviewPi * (0.5f - static_cast<float>(i) / kStacks);
            for (int j = 0; j <= kSlices; j++) {
                const float longitude = 2.0f * kPreviewPi * j / kSlices;
                PreviewVertex vertex;
                vertex.normal = Vector3(std::cos(latitude) * std::sin(longitude), std::sin(latitude), std::cos(latitude) * std::cos(longitude));
                vertex.position = vertex.normal;
                vertex.tangent = Vector3(std::cos(longitude), 0.0f, -std::sin(longitude));
                vertex.uv = Vector2(static_cast<float>(j) / kSlices * 2.0f, static_cast<float>(i) / kStacks);
                vertices.push_back(vertex);
            }
        }
        for (int i = 0; i < kStacks; i++) {
            for (int j = 0; j < kSlices; j++) {
                const uint16_t a = static_cast<uint16_t>(i * (kSlices + 1) + j), b = static_cast<uint16_t>(a + kSlices + 1);
                for (uint16_t index : {a, b, static_cast<uint16_t>(a + 1), static_cast<uint16_t>(a + 1), b, static_cast<uint16_t>(b + 1)}) indices.push_back(index);
            }
        }
    }

    void quadGeometry(std::vector<PreviewVertex>& vertices, std::vector<uint16_t>& indices) {
        for (int i = 0; i < 4; i++) {
            const float x = i == 1 || i == 2 ? 1.0f : -1.0f, y = i >= 2 ? 1.0f : -1.0f;
            vertices.push_back({Vector3(x, y, 0.0f), Vector3(0.0f, 0.0f, 1.0f), Vector3(1.0f, 0.0f, 0.0f), Vector2(0.5f + 0.5f * x, 0.5f - 0.5f * y)});
        }
        indices = {0, 1, 2, 0, 2, 3};
    }

    bool texturePending(const Texture& texture) {
        if (texture.isFramebuffer() || texture.empty() || CameraTextureLink::isCameraTexture(texture)) return false;
        const std::string id = texture.getRenderId();
        return !id.empty() && !TexturePool::get(id);
    }

    bool materialTexturesPending(const Material& material) {
        for (const Texture* texture : {&material.baseColorTexture, &material.emissiveTexture, &material.metallicRoughnessTexture, &material.occlusionTexture, &material.normalTexture})
            if (texturePending(*texture)) return true;
        return std::any_of(material.shaderTextures.begin(), material.shaderTextures.end(), [](const auto& texture) { return texturePending(texture.second); });
    }

    float randomIn(std::mt19937& random, float low, float high) {
        return low + (high - low) * static_cast<float>(random() >> 8) / static_cast<float>(0xffffffu);
    }

    std::string bitNames(uint64_t bits) {
        std::string names;
        for (int bit = 0; bit < 64; bit++)
            if (bits & meshBit(bit)) names += (names.empty() ? "" : ",") + ShaderPool::getShaderPropertyName(ShaderType::MESH, bit);
        return names;
    }

}

std::string PreviewView::name() const {
    char text[96];
    std::snprintf(text, sizeof(text), "%s, lights %d, %g s, %s", shape == Shape::Sphere ? "sphere" : "quad", lights + 1, time, random ? "random values" : "the material's values");
    return text;
}

void randomizeMaterial(Material& material, const std::string& shader, uint32_t seed) {
    const std::shared_ptr<const ShaderManifest> manifest = ShaderManifests::get(shader);
    if (!manifest || !manifest->present) {
        std::mt19937 random(seed);
        const float alpha = material.baseColorFactor.w;
        material.baseColorFactor = Vector4(randomIn(random, 0.0f, 1.0f), randomIn(random, 0.0f, 1.0f), randomIn(random, 0.0f, 1.0f), alpha);
        material.metallicFactor = randomIn(random, 0.0f, 1.0f);
        material.roughnessFactor = randomIn(random, 0.05f, 1.0f);
        material.emissiveFactor = Vector3(randomIn(random, 0.0f, 0.5f), randomIn(random, 0.0f, 0.5f), randomIn(random, 0.0f, 0.5f));
        return;
    }
    for (const ShaderManifestProperty& property : manifest->properties) {
        // of its own name: a version that lacks another property gets the same values for this one
        std::mt19937 random(seed ^ fnv1a32(property.member));
        Vector4 value = property.defaultValue;
        switch (property.kind) {
            case ShaderPropertyKind::RANGE: value.x = randomIn(random, property.min, property.max); break;
            case ShaderPropertyKind::TOGGLE: value.x = random() & 1u ? 1.0f : 0.0f; break;
            case ShaderPropertyKind::CHOICE: value.x = property.choices.empty() ? 0.0f : static_cast<float>(random() % property.choices.size()); break;
            case ShaderPropertyKind::COLOR:
            case ShaderPropertyKind::HDRCOLOR:
                value = Vector4(randomIn(random, 0.0f, 1.0f), randomIn(random, 0.0f, 1.0f), randomIn(random, 0.0f, 1.0f), property.defaultValue.w);
                break;
            default: continue;   // no range declared: the material's value
        }
        ShaderUniforms::set(material.shaderParams, property.member, value);
    }
}

PreviewMaterial previewMaterial(Project* project, ShaderKey key, const CostDevice& device) {
    PreviewMaterial found;
    for (SceneProject* open : project->getScenesAndPrefabStages()) {
        if (!open->scene) continue;
        for (Entity entity : open->entities) {
            const MeshComponent* mesh = open->scene->findComponent<MeshComponent>(entity);
            for (unsigned int s = 0; mesh && s < mesh->numSubmeshes; s++) {
                const std::optional<ShaderKey> drawn = submeshShader(project, open->scene, entity, s, device);
                if (!drawn || !(*drawn == key)) continue;
                found.material = mesh->submeshes[s].material;
                found.uniforms = mesh->shaderUniforms;
                // Property Overrides win over both
                for (const ShaderPropertyOverrides* overrides : {&mesh->propertyOverrides.get(), &mesh->submeshes[s].propertyOverrides.get()}) {
                    for (const auto& [name, value] : overrides->values) ShaderUniforms::set(found.material.shaderParams, name, value);
                    for (const auto& [name, texture] : overrides->textures) {
                        if (name == "baseColorTexture") found.material.baseColorTexture = texture;
                        else ShaderLibraryValues::setTexture(found.material.shaderTextures, name, texture);
                    }
                }
                found.post = std::make_shared<PostProcessingSettings>(open->scene->getPostProcessing());
                found.fromScene = true;
                return found;
            }
        }
    }

    const uint64_t bits = ShaderPool::getPropertiesFromKey(key);
    const std::string shader = ShaderPool::getCustomShaderName(ShaderPool::getCustomIdFromKey(key));
    Material& material = found.material;
    for (const std::string& feature : ShaderReference::getFeatures(shader))
        if (!ShaderReference::isBlendDefine(feature)) material.shaderFeatures.push_back(feature);
    material.baseColorFactor = Vector4(0.8f, 0.55f, 0.35f, 1.0f);
    material.metallicFactor = 0.3f;
    material.roughnessFactor = 0.4f;
    if (bits & kAlphaMaskBit) material.alphaMode = MaterialAlphaMode::MASK;
    if (bits & kAlphaOpaqueBit) material.alphaMode = MaterialAlphaMode::ALPHA_OPAQUE;
    const bool pixelLights = bits & kLightsBit, vertexLights = bits & kVertexLightsBit;
    if (vertexLights) material.lighting = pixelLights ? MaterialLighting::MIXED : MaterialLighting::VERTEX;
    if (bits & kNormalMapBit) material.normalTexture = Texture("shadercost|normals", pixelData(testNormalPixels(), kTestTextureSize));
    if (const std::shared_ptr<const ShaderManifest> manifest = ShaderManifests::get(shader); manifest && manifest->present) {
        for (const ShaderManifestTexture& texture : manifest->textures)
            if (!texture.cube && texture.defaultTexture == ShaderTextureDefault::WHITE) ShaderLibraryValues::setTexture(material.shaderTextures, texture.uniform, testTexture());
    } else if (bits & (kUv1Bit | kUv2Bit)) {
        material.baseColorTexture = testTexture();
    }
    return found;
}

struct ShaderPreviewScene::Impl {
    Project* project = nullptr;
    ShaderKey key;
    std::string shader;
    PreviewMaterial source;
    Scene* scene = nullptr;
    std::unique_ptr<Camera> camera;
    std::unique_ptr<Light> sun, lamp;
    std::unique_ptr<Skybox> sky;
    std::unique_ptr<Fog> fog;
    std::unique_ptr<Mesh> shapes[2];
    Framebuffer target;
    bool loaded = false;
    bool warmed = false;
    // what the shapes were last given
    bool dressed = false;
    bool random = false;
    uint32_t seed = 0;

    ~Impl() {
        for (std::unique_ptr<Mesh>& shape : shapes) shape.reset();
        fog.reset();
        sky.reset();
        lamp.reset();
        sun.reset();
        camera.reset();
        delete scene;
        target.destroy();
    }

    MeshComponent& mesh(int shape) const { return shapes[shape]->getComponent<MeshComponent>(); }

    void dress(bool randomValues, uint32_t randomSeed) {
        if (dressed && random == randomValues && (!randomValues || seed == randomSeed)) return;
        Material material = source.material;
        material.shader = ShaderReference::getBase(shader);
        if (randomValues) {
            randomizeMaterial(material, shader, randomSeed);
        }
        for (const std::unique_ptr<Mesh>& shape : shapes) {
            shape->setMaterial(material);
            for (const auto& [name, value] : source.uniforms) shape->setShaderUniform(name, value);
        }
        dressed = true;
        random = randomValues;
        seed = randomSeed;
    }
};

ShaderPreviewScene::ShaderPreviewScene(Project* project, ShaderKey key, const std::string& shader, const PreviewMaterial& material, bool directionalLights) : impl(std::make_unique<Impl>()) {
    const ShaderManifests::DrawnScope drawing;   // `shader` may have no files
    Impl& d = *impl;
    d.project = project;
    d.key = key;
    d.shader = shader;
    d.source = material;
    const uint64_t bits = ShaderPool::getPropertiesFromKey(key);
    d.scene = new Scene(EntityPool::System);
    d.scene->setMaxLightsPerObject(bits & kFourLightsBit ? 4 : bits & kSixteenLightsBit ? 16 : 8);
    if ((bits & ShaderPool::getPostColorProperty(ShaderType::MESH)) && material.post) d.scene->setPostProcessing(*material.post);
    d.camera = std::make_unique<Camera>(d.scene);
    d.camera->setType(CameraType::CAMERA_PERSPECTIVE);
    d.camera->setAutoResize(false);
    d.camera->setPerspective(Angle::degToDefault(45.0f), 1.0f, 0.1f, 50.0f);
    d.camera->setPosition(0.0f, 0.0f, 3.0f);
    d.camera->setTarget(0.0f, 0.0f, 0.0f);
    d.scene->setCamera(d.camera.get());

    const std::vector<std::string> features = ShaderReference::getFeatures(shader);
    d.scene->setLitQuality(std::find(features.begin(), features.end(), MaterialPbr::LIT_QUALITY_DEFINE) != features.end() ? LitQuality::HIGH : LitQuality::STANDARD);

    if (bits & (kLightsBit | kVertexLightsBit)) {
        d.sun = std::make_unique<Light>(d.scene);
        d.sun->setType(LightType::DIRECTIONAL);
        d.sun->setDirection(-0.4f, -0.5f, -0.6f);
        d.sun->setIntensity(3.0f);
        d.sun->setShadows((bits & kShadowsBit) != 0);
    }
    if ((bits & (kLightsBit | kVertexLightsBit)) && !directionalLights) {
        d.lamp = std::make_unique<Light>(d.scene);
        d.lamp->setType(LightType::POINT);
        d.lamp->setPosition(1.2f, 1.0f, 1.6f);
        d.lamp->setColor(1.0f, 0.75f, 0.5f);
        d.lamp->setRange(8.0f);
        d.lamp->setShadows(false);
    }
    if (bits & kEnvironmentBit) {
        d.sky = std::make_unique<Skybox>(d.scene);
        d.sky->getComponent<SkyboxComponent>().visible = false;
        const std::array<std::vector<uint32_t>, 6>& faces = skyFaces();
        d.sky->setTextures("shadercost|sky", pixelData(faces[0], kSkyFaceSize), pixelData(faces[1], kSkyFaceSize), pixelData(faces[2], kSkyFaceSize),
                           pixelData(faces[3], kSkyFaceSize), pixelData(faces[4], kSkyFaceSize), pixelData(faces[5], kSkyFaceSize));
    }
    if (bits & kFogBit) {
        d.fog = std::make_unique<Fog>(d.scene);
        d.fog->setType(FogType::LINEAR);
        d.fog->setColor(0.5f, 0.6f, 0.7f);
        d.fog->setLinearStartEnd(1.0f, 6.0f);
    }

    MeshSystem& system = *d.scene->getSystem<MeshSystem>();
    for (int shape = 0; shape < 2; shape++) {
        d.shapes[shape] = std::make_unique<Mesh>(d.scene);
        std::vector<PreviewVertex> vertices;
        std::vector<uint16_t> indices;
        if (shape == static_cast<int>(PreviewView::Shape::Sphere)) sphereGeometry(vertices, indices);
        else quadGeometry(vertices, indices);
        d.shapes[shape]->setPosition(kApart * static_cast<float>(shape), 0.0f, 0.0f);
        MeshComponent& mesh = d.mesh(shape);
        fillMesh(system, mesh, bits, vertices, indices);
        mesh.receiveLights = (bits & kUnlitBit) == 0;
        mesh.receiveIBL = (bits & kEnvironmentBit) != 0;
        mesh.receiveShadows = (bits & kShadowsBit) != 0;
        mesh.castShadows = (bits & kShadowsBit) != 0;
    }

    const ColorFormat format = ColorFormat::RGBA16F;
    d.target.setColorAttachments(1, &format);
    d.target.setWidth(kPreviewSize);
    d.target.setHeight(kPreviewSize);
}

ShaderPreviewScene::~ShaderPreviewScene() = default;

OffscreenDraw ShaderPreviewScene::draw(const PreviewView& view, uint32_t seed, FloatImage& image, std::string& waitingFor) {
    const ShaderManifests::DrawnScope drawing;
    Impl& d = *impl;
    if (!Engine::isViewLoaded()) {
        waitingFor = "the graphics view";
        return OffscreenDraw::Wait;
    }
    d.dress(view.random, seed);
    const int shape = static_cast<int>(view.shape);
    // apart, so each is alone in the camera and both stay loaded
    const float side = kApart * static_cast<float>(shape);
    d.camera->setPosition(side, 0.0f, 3.0f);
    d.camera->setTarget(side, 0.0f, 0.0f);
    if (d.lamp) d.lamp->setPosition(side + 1.2f, 1.0f, 1.6f);
    if (d.sun) d.sun->setIntensity(view.lights == 0 ? 3.0f : 0.6f);
    if (d.lamp) d.lamp->setIntensity(view.lights == 0 ? 0.0f : 6.0f);
    d.scene->setBackgroundColor(view.lights == 0 ? Vector4(0.05f, 0.06f, 0.08f, 1.0f) : Vector4(0.75f, 0.85f, 0.9f, 1.0f));
    if (!d.loaded) {
        d.scene->load();
        d.loaded = true;
    }
    if (!d.target.isCreated()) d.target.create();
    d.scene->update(0.0);

    Engine::ViewLayer layer;
    layer.scene = d.scene;
    layer.camera = d.camera->getEntity();
    layer.viewRect = Rect(0.0f, 0.0f, static_cast<float>(kPreviewSize), static_cast<float>(kPreviewSize));
    layer.postProcessing = d.source.post != nullptr;
    layer.disableFog = d.fog == nullptr;
    const double pinned = Engine::hasPinnedShaderTime() ? Engine::getPinnedShaderTime() : -1.0;
    Engine::setPinnedShaderTime(view.time);
    std::vector<uint8_t> bytes;
    const OffscreenDraw drawn = drawOffscreenWith(SHADER_COMPARE_VIEW_ID, d.target, {layer}, d.warmed, waitingFor, [&]() {
        return FrameReadback::readTexture(d.target.getRender().getColorTexture(), kPreviewSize, kPreviewSize, 8, bytes);
    }, [&](std::string& why) {
        const MeshComponent& mesh = d.mesh(shape);
        if (!mesh.loadCalled || !mesh.loaded || mesh.needReload || mesh.needVariantReload) {
            why = "the shader";
            return false;
        }
        const Submesh& submesh = mesh.submeshes[0];
        if (ShaderPool::isBuildStandIn(ShaderType::MESH, submesh.shaderProperties, submesh.customShaderId)) {
            why = "the shader";
            return false;
        }
        if (materialTexturesPending(submesh.material)) {
            why = "the textures";
            return false;
        }
        return true;
    });
    Engine::setPinnedShaderTime(pinned);
    if (drawn == OffscreenDraw::Wait) return drawn;

    image.width = image.height = kPreviewSize;
    image.rgba.resize(bytes.size() / 2);
    for (size_t i = 0; i < image.rgba.size(); i++) {
        uint16_t half = 0;
        std::memcpy(&half, bytes.data() + i * 2, 2);
        image.rgba[i] = halfToFloat(half);
    }
    return drawn;
}

std::string ShaderPreviewScene::mismatch(const CostDevice& device) const {
    const ShaderManifests::DrawnScope drawing;
    const std::optional<ShaderKey> drawn = submeshShader(impl->project, impl->scene, impl->shapes[0]->getEntity(), 0, device);
    if (!drawn) return "the preview did not load";
    const uint64_t measured = ShaderPool::getPropertiesFromKey(impl->key), here = ShaderPool::getPropertiesFromKey(*drawn);
    const std::vector<std::string> measuredFeatures = ShaderReference::getFeatures(impl->shader);
    const std::vector<std::string> drawnFeatures = ShaderReference::getFeatures(ShaderPool::getCustomShaderName(ShaderPool::getCustomIdFromKey(*drawn)));
    std::string text;
    const auto add = [&text](const std::string& what, const std::string& names) {
        if (!names.empty()) text += (text.empty() ? "" : ", ") + what + " " + names;
    };
    add("without", bitNames(measured & ~here));
    add("with", bitNames(here & ~measured));
    std::string missing, extra;
    for (const std::string& feature : measuredFeatures)
        if (std::find(drawnFeatures.begin(), drawnFeatures.end(), feature) == drawnFeatures.end()) missing += (missing.empty() ? "" : ",") + feature;
    for (const std::string& feature : drawnFeatures)
        if (std::find(measuredFeatures.begin(), measuredFeatures.end(), feature) == measuredFeatures.end()) extra += (extra.empty() ? "" : ",") + feature;
    add("without", missing);
    add("with", extra);
    return text;
}

}
