// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "render/DrawCoverage.h"

#include "render/ViewDrawMode.h"

#ifdef JE_VIEW_DRAW_MODES
#include "SokolSystem.h"
#include "pool/ShaderPool.h"
#include "render/CameraRender.h"
#include "render/DrawSource.h"
#include "render/FramebufferRender.h"
#include "render/FrameReadback.h"
#include "render/SystemRender.h"
#include "sokol_gfx.h"
#include "texture/TexturePrepare.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <utility>
#endif

using namespace jasperengine;

bool DrawCoverageResult::needsVariants() const{
    for (const DrawCoverageShader& shader : shaders)
        if (shader.state == DrawCoverageShader::State::NeedsVariant)
            return true;
    return false;
}

bool DrawCoverageResult::needsRoom() const{
    for (const DrawCoverageShader& shader : shaders)
        if (shader.state == DrawCoverageShader::State::NoRoom)
            return true;
    return false;
}

#ifdef JE_VIEW_DRAW_MODES

namespace {

    using State = DrawCoverageShader::State;

    constexpr uint32_t NONE = ~0u;
    // a shader's number is written as two digits, exact in half floats too
    constexpr int ID_BASE = 1024;
    // the counts of a half float target stop being exact here
    constexpr float HALF_LIMIT = 2048.0f;
    constexpr int CHANNELS = 4;

    struct Rect4 {
        int x = 0, y = 0, width = 0, height = 0;
        bool originTopLeft = true;
        bool set = false;   // false: the whole target
    };

    struct Block {
        uint32_t offset = 0;
        uint32_t size = 0;   // 0: not applied
    };

    struct RecordedDraw {
        uint32_t pipeline = SG_INVALID_ID;
        uint32_t bindings = NONE;
        Block blocks[SG_MAX_UNIFORMBLOCK_BINDSLOTS];
        Rect4 viewport;
        Rect4 scissor;
        int base = 0, elements = 0, instances = 0, baseVertex = 0, baseInstance = 0;
        bool extended = false;
        uint32_t shader = 0;   // index in the result
    };

    // The passes that go on over the same depth buffer: replayed as one
    struct Group {
        int width = 0;
        int height = 0;
        uint32_t depthImage = SG_INVALID_ID;
        float clearDepth = 1.0f;
        uint8_t clearStencil = 0;
        std::vector<uint32_t> draws;
    };

    enum class Kind : uint8_t {
        Geometry,     // drawn again and counted
        FullScreen,   // covers its viewport
        Other,        // unknown
        LeftOut       // a depth or shadow pass
    };

    struct PipelineInfo {
        sg_pipeline_desc desc = {};
        bool blended = false;
        bool writesColor = true;
        bool writesStencil = false;
    };

    enum class Mode : uint8_t { Lay, Number, Count };

    struct Recorder {
        bool recording = false;
        DrawCoverageRequest request;
        DrawCoverageResult result;
        sg_trace_hooks previous = {};

        std::vector<uint8_t> uniforms;
        std::vector<sg_bindings> bindings;
        std::vector<RecordedDraw> draws;
        std::vector<Group> groups;
        std::map<uint32_t, uint32_t> shaderIndex;      // handle -> index in the result
        std::vector<Kind> kinds;                       // of the result's shaders
        std::map<uint32_t, PipelineInfo> pipelines;

        // the open pass
        bool inPass = false;
        std::string passLabel;
        int passWidth = 0;
        int passHeight = 0;
        uint32_t passGroup = NONE;
        sg_attachments passAttachments = {};
        sg_pass_action passAction = {};
        RecordedDraw current;

        void clearFrame(){
            uniforms.clear();
            bindings.clear();
            draws.clear();
            groups.clear();
            shaderIndex.clear();
            kinds.clear();
            pipelines.clear();
            inPass = false;
        }
    };

    Recorder& recorder(){
        static Recorder* r = new Recorder();
        return *r;
    }

    Kind kindOf(ShaderType type){
        switch (type){
            case ShaderType::MESH:
            case ShaderType::SKYBOX:
            case ShaderType::UI:
            case ShaderType::POINTS:
            case ShaderType::LINES:
            case ShaderType::PARTICLES:
            case ShaderType::BACKGROUND:
                return Kind::Geometry;
            case ShaderType::DEPTH:
            case ShaderType::GBUFFER:
            case ShaderType::SHADOW2D:
            case ShaderType::SHADOW_CACHE:
            case ShaderType::PASS_PREVIEW:
            case ShaderType::PROBE_FILTER:
                return Kind::LeftOut;
            case ShaderType::SSAO:
            case ShaderType::SSAO_BLUR:
            case ShaderType::SSR:
            case ShaderType::SSR_BLUR:
            case ShaderType::COMPOSITE:
            case ShaderType::BLIT:
            case ShaderType::POSTPROCESS:
            case ShaderType::BLOOM:
            case ShaderType::ATMOSPHERE_DEPTH:
            case ShaderType::VOLUMETRIC_FOG:
            case ShaderType::ATMOSPHERE_DENOISE:
            case ShaderType::VOLUMETRIC_CLOUDS:
            case ShaderType::SKY_COMPOSITE:
            case ShaderType::VOLUMETRIC_COMPOSITE:
            case ShaderType::LIGHTING_PASS:
            case ShaderType::TRANSITION:
            case ShaderType::CAVITY:
            case ShaderType::VFX_SCREEN:
                return Kind::FullScreen;
            default:
                return Kind::Other;
        }
    }

    const PipelineInfo& pipelineInfo(Recorder& r, uint32_t id){
        const auto [it, inserted] = r.pipelines.try_emplace(id);
        PipelineInfo& info = it->second;
        if (!inserted)
            return info;
        info.desc = sg_query_pipeline_desc({id});
        const sg_blend_state& blend = info.desc.colors[0].blend;
        info.blended = blend.enabled && !(blend.src_factor_rgb == SG_BLENDFACTOR_ONE && blend.dst_factor_rgb == SG_BLENDFACTOR_ZERO);
        info.writesColor = info.desc.color_count > 0 && info.desc.colors[0].write_mask != SG_COLORMASK_NONE;
        const auto changes = [](const sg_stencil_face_state& face){
            return face.fail_op > SG_STENCILOP_KEEP || face.depth_fail_op > SG_STENCILOP_KEEP || face.pass_op > SG_STENCILOP_KEEP;
        };
        info.writesStencil = info.desc.stencil.enabled && info.desc.stencil.write_mask != 0 &&
                             (changes(info.desc.stencil.front) || changes(info.desc.stencil.back));
        return info;
    }

    // ---- recording

    void openGroup(Recorder& r){
        if (r.passGroup != NONE)
            return;
        const sg_view depthView = r.passAttachments.depth_stencil;
        const uint32_t depthImage = depthView.id != SG_INVALID_ID ? sg_query_view_image(depthView).id : (uint32_t)SG_INVALID_ID;
        if (depthImage != SG_INVALID_ID && r.passAction.depth.load_action == SG_LOADACTION_LOAD){
            for (size_t g = r.groups.size(); g-- > 0; ){
                if (r.groups[g].depthImage != depthImage)
                    continue;
                if (r.groups[g].width == r.passWidth && r.groups[g].height == r.passHeight)
                    r.passGroup = (uint32_t)g;
                break;
            }
            if (r.passGroup != NONE)
                return;
        }
        Group group;
        group.width = r.passWidth;
        group.height = r.passHeight;
        group.depthImage = depthImage;
        if (r.passAction.depth.load_action == SG_LOADACTION_CLEAR){
            group.clearDepth = r.passAction.depth.clear_value;
            group.clearStencil = r.passAction.stencil.clear_value;
        }
        r.passGroup = (uint32_t)r.groups.size();
        r.groups.push_back(std::move(group));
    }

    void onBeginPass(const sg_pass* pass, void*){
        Recorder& r = recorder();
        r.inPass = !pass->compute;
        r.passLabel = pass->label ? pass->label : "";
        r.passGroup = NONE;
        r.passAttachments = pass->attachments;
        r.passAction = pass->action;
        const bool color = pass->attachments.colors[0].id != SG_INVALID_ID;
        const sg_view view = color ? pass->attachments.colors[0] : pass->attachments.depth_stencil;
        if (view.id != SG_INVALID_ID){
            const sg_view_desc desc = sg_query_view_desc(view);
            const int mip = color ? desc.color_attachment.mip_level : desc.depth_stencil_attachment.mip_level;
            const sg_image image = sg_query_view_image(view);
            r.passWidth = std::max(1, sg_query_image_width(image) >> mip);
            r.passHeight = std::max(1, sg_query_image_height(image) >> mip);
        }else{
            r.passWidth = pass->swapchain.width;
            r.passHeight = pass->swapchain.height;
        }
        r.current = RecordedDraw();
        if (r.previous.begin_pass) r.previous.begin_pass(pass, r.previous.user_data);
    }

    void onEndPass(void*){
        Recorder& r = recorder();
        r.inPass = false;
        if (r.previous.end_pass) r.previous.end_pass(r.previous.user_data);
    }

    void onViewport(int x, int y, int width, int height, bool originTopLeft, void*){
        Recorder& r = recorder();
        r.current.viewport = {x, y, width, height, originTopLeft, true};
        if (r.previous.apply_viewport) r.previous.apply_viewport(x, y, width, height, originTopLeft, r.previous.user_data);
    }

    void onScissor(int x, int y, int width, int height, bool originTopLeft, void*){
        Recorder& r = recorder();
        r.current.scissor = {x, y, width, height, originTopLeft, true};
        if (r.previous.apply_scissor_rect) r.previous.apply_scissor_rect(x, y, width, height, originTopLeft, r.previous.user_data);
    }

    void onPipeline(sg_pipeline pipeline, void*){
        Recorder& r = recorder();
        r.current.pipeline = pipeline.id;
        // sokol asks for both again after a pipeline
        r.current.bindings = NONE;
        for (Block& block : r.current.blocks)
            block = Block();
        if (r.previous.apply_pipeline) r.previous.apply_pipeline(pipeline, r.previous.user_data);
    }

    void onBindings(const sg_bindings* bindings, void*){
        Recorder& r = recorder();
        r.current.bindings = (uint32_t)r.bindings.size();
        r.bindings.push_back(*bindings);
        if (r.previous.apply_bindings) r.previous.apply_bindings(bindings, r.previous.user_data);
    }

    void onUniforms(int slot, const sg_range* data, void*){
        Recorder& r = recorder();
        if (slot >= 0 && slot < SG_MAX_UNIFORMBLOCK_BINDSLOTS && data && data->ptr){
            r.current.blocks[slot] = {(uint32_t)r.uniforms.size(), (uint32_t)data->size};
            const uint8_t* bytes = static_cast<const uint8_t*>(data->ptr);
            r.uniforms.insert(r.uniforms.end(), bytes, bytes + data->size);
        }
        if (r.previous.apply_uniforms) r.previous.apply_uniforms(slot, data, r.previous.user_data);
    }

    // The part of the pass a full-screen draw covers
    double coveredPixels(const Recorder& r, const RecordedDraw& draw){
        int left = 0, top = 0, right = r.passWidth, bottom = r.passHeight;
        for (const Rect4* rect : {&draw.viewport, &draw.scissor}){
            if (!rect->set)
                continue;
            const int y = rect->originTopLeft ? rect->y : r.passHeight - rect->y - rect->height;
            left = std::max(left, rect->x);
            top = std::max(top, y);
            right = std::min(right, rect->x + rect->width);
            bottom = std::min(bottom, y + rect->height);
        }
        return (double)std::max(0, right - left) * (double)std::max(0, bottom - top);
    }

    void recordDraw(int base, int elements, int instances, int baseVertex, int baseInstance, bool extended){
        Recorder& r = recorder();
        if (!r.inPass || elements <= 0 || instances <= 0 || r.current.pipeline == SG_INVALID_ID)
            return;
        const uint32_t handle = pipelineInfo(r, r.current.pipeline).desc.shader.id;
        const auto [it, inserted] = r.shaderIndex.try_emplace(handle, (uint32_t)r.result.shaders.size());
        if (inserted){
            DrawCoverageShader shader;
            shader.shader = handle;
            shader.pass = r.passLabel;
            shader.entity = drawsource::current.entity;
            shader.scene = drawsource::current.scene;
            ShaderKey key;
            const bool known = ShaderPool::findKeyOfHandle(handle, key);
            const Kind kind = known ? kindOf(ShaderPool::getShaderTypeFromKey(key)) : Kind::Other;
            shader.fullScreen = kind == Kind::FullScreen;
            if (kind == Kind::FullScreen) shader.state = State::Counted;
            else if (kind == Kind::Other) shader.reason = known ? "this kind of draw is not counted" : "not a shader of the shader pool";
            r.result.shaders.push_back(std::move(shader));
            r.kinds.push_back(kind);
        }
        DrawCoverageShader& shader = r.result.shaders[it->second];
        const Kind kind = r.kinds[it->second];
        if (kind != Kind::LeftOut){
            r.result.width = r.passWidth;
            r.result.height = r.passHeight;
        }
        // a reflection probe's capture is not the frame's: it runs when the probe changes
        if (r.passLabel.rfind("reflection probe", 0) == 0)
            return;
        shader.draws++;
        if (kind == Kind::FullScreen)
            shader.fragments += coveredPixels(r, r.current);
        if (kind != Kind::Geometry)
            return;
        openGroup(r);
        RecordedDraw draw = r.current;
        draw.base = base;
        draw.elements = elements;
        draw.instances = instances;
        draw.baseVertex = baseVertex;
        draw.baseInstance = baseInstance;
        draw.extended = extended;
        draw.shader = it->second;
        r.groups[r.passGroup].draws.push_back((uint32_t)r.draws.size());
        r.draws.push_back(draw);
    }

    void onDraw(int base, int elements, int instances, void*){
        recordDraw(base, elements, instances, 0, 0, false);
        const Recorder& r = recorder();
        if (r.previous.draw) r.previous.draw(base, elements, instances, r.previous.user_data);
    }

    void onDrawExtended(int base, int elements, int instances, int baseVertex, int baseInstance, void*){
        recordDraw(base, elements, instances, baseVertex, baseInstance, true);
        const Recorder& r = recorder();
        if (r.previous.draw_ex) r.previous.draw_ex(base, elements, instances, baseVertex, baseInstance, r.previous.user_data);
    }

    void installHooks(Recorder& r){
        // over the hooks installed (SokolTraceHub's), which go on seeing everything
        sg_trace_hooks none = {};
        r.previous = sg_install_trace_hooks(&none);
        sg_trace_hooks hooks = r.previous;
        hooks.begin_pass = onBeginPass;
        hooks.end_pass = onEndPass;
        hooks.apply_viewport = onViewport;
        hooks.apply_scissor_rect = onScissor;
        hooks.apply_pipeline = onPipeline;
        hooks.apply_bindings = onBindings;
        hooks.apply_uniforms = onUniforms;
        hooks.draw = onDraw;
        hooks.draw_ex = onDrawExtended;
        sg_install_trace_hooks(&hooks);
    }

    void stopRecording(Recorder& r){
        if (!r.recording)
            return;
        sg_install_trace_hooks(&r.previous);
        r.previous = {};
        r.recording = false;
    }

    // ---- counting

    class Counter {
    public:
        explicit Counter(Recorder& r): r(r){
            const RenderFeatures& features = SystemRender::getFeatures();
            // whole numbers up to 16 million in a full float, 2048 in a half one
            full = features.renderRGBA32F && features.blendRGBA32F;
            usable = full || (features.renderRGBA16F && features.blendRGBA16F);
        }
        ~Counter(){
            for (const auto& [key, pipeline] : made)
                sg_destroy_pipeline(pipeline);
            if (target.isCreated())
                target.destroyFramebuffer();
        }

        void run(){
            if (!usable){
                for (size_t s = 0; s < r.kinds.size(); s++)
                    if (r.kinds[s] == Kind::Geometry)
                        setUnknown(s, "this device blends into no float target");
                return;
            }
            settleStates();
            expectCounts();
            for (const Group& group : r.groups){
                if (!countGroup(group))
                    break;
            }
            for (size_t s = 0; s < r.kinds.size(); s++){
                if (r.kinds[s] != Kind::Geometry || !counts(s))
                    continue;
                if (saturated.count(s)) setUnknown(s, "more than 2048 of its draws overlap in a pixel, past what this device counts");
                else if (failed.count(s)) setUnknown(s, failed[s]);
                // some group it draws in was not reached
                else if (counted[s] < drawnIn[s]) r.result.shaders[s].state = State::NoRoom;
            }
        }

    private:
        Recorder& r;
        bool full = false;
        bool usable = false;
        FramebufferRender target;
        int targetWidth = 0;
        int targetHeight = 0;
        std::map<std::pair<uint32_t, uint32_t>, sg_pipeline> made;   // (pipeline, mode and number)
        std::unordered_set<size_t> saturated;
        // the counts each shader needs (a group's opaque draws of it, its blended ones) and those made
        std::vector<int> drawnIn;
        std::vector<int> counted;
        std::map<size_t, std::string> failed;

        void setUnknown(size_t shader, const std::string& reason){
            r.result.shaders[shader].state = State::Unknown;
            r.result.shaders[shader].reason = reason;
            r.result.shaders[shader].fragments = 0.0;
        }
        bool counts(size_t shader) const { return r.result.shaders[shader].state == State::Counted; }

        void settleStates(){
            for (size_t s = 0; s < r.kinds.size(); s++){
                if (r.kinds[s] != Kind::Geometry)
                    continue;
                DrawCoverageShader& shader = r.result.shaders[s];
                const auto refused = r.request.refused.find(shader.shader);
                if (refused != r.request.refused.end()) setUnknown(s, refused->second);
                else if (r.request.done.count(shader.shader)) setUnknown(s, "counted before");
                else if (!r.request.counting.count(shader.shader)) shader.state = State::NeedsVariant;
                else shader.state = State::Counted;
            }
        }

        void expectCounts(){
            drawnIn.assign(r.result.shaders.size(), 0);
            counted.assign(r.result.shaders.size(), 0);
            for (const Group& group : r.groups){
                std::set<std::pair<uint32_t, bool>> seen;   // shader, blended
                for (uint32_t d : group.draws){
                    const PipelineInfo& info = pipelineInfo(r, r.draws[d].pipeline);
                    if (info.writesColor && seen.insert({r.draws[d].shader, info.blended}).second)
                        drawnIn[r.draws[d].shader]++;
                }
            }
        }

        // The pipeline of a recorded one in a mode; `number` the shader's for Number, the channel for Count.
        // `keepsDepth`: a blended draw writes the depth it writes in the frame
        sg_pipeline pipelineFor(const RecordedDraw& draw, Mode mode, int number, bool keepsDepth){
            const uint32_t variant = ((uint32_t)number << 3) | ((uint32_t)mode << 1) | (keepsDepth ? 1u : 0u);
            const auto [it, inserted] = made.try_emplace({draw.pipeline, variant}, sg_pipeline{SG_INVALID_ID});
            if (!inserted)
                return it->second;
            const PipelineInfo& info = pipelineInfo(r, draw.pipeline);
            sg_pipeline_desc desc = info.desc;
            const auto counting = r.request.counting.find(r.result.shaders[draw.shader].shader);
            if (counting != r.request.counting.end())
                desc.shader.id = counting->second;
            desc.sample_count = 1;
            desc.alpha_to_coverage_enabled = false;
            if (desc.depth.pixel_format == SG_PIXELFORMAT_NONE){
                desc.depth.compare = SG_COMPAREFUNC_ALWAYS;
                desc.depth.write_enabled = false;
            }
            if (desc.depth.pixel_format != SG_PIXELFORMAT_DEPTH_STENCIL)
                desc.stencil.enabled = false;
            desc.depth.pixel_format = SG_PIXELFORMAT_DEPTH_STENCIL;
            if (info.blended && !keepsDepth)
                desc.depth.write_enabled = false;
            desc.color_count = 1;
            sg_color_target_state color = {};
            color.pixel_format = full ? SG_PIXELFORMAT_RGBA32F : SG_PIXELFORMAT_RGBA16F;
            color.write_mask = SG_COLORMASK_NONE;
            if (mode == Mode::Number){
                // 1 times the blend colour, over what was there
                color.write_mask = SG_COLORMASK_RGBA;
                color.blend.enabled = true;
                color.blend.src_factor_rgb = SG_BLENDFACTOR_BLEND_COLOR;
                color.blend.dst_factor_rgb = SG_BLENDFACTOR_ZERO;
                color.blend.src_factor_alpha = SG_BLENDFACTOR_ZERO;
                color.blend.dst_factor_alpha = SG_BLENDFACTOR_ZERO;
                desc.blend_color = {(float)(number % ID_BASE), (float)(number / ID_BASE), 0.0f, 0.0f};
            }else if (mode == Mode::Count){
                color.write_mask = (sg_color_mask)(1 << number);
                color.blend.enabled = true;
                color.blend.src_factor_rgb = color.blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
                color.blend.dst_factor_rgb = color.blend.dst_factor_alpha = SG_BLENDFACTOR_ONE;
            }
            for (sg_color_target_state& state : desc.colors)
                state = {};
            desc.colors[0] = color;
            desc.label = "draw-coverage-pipeline";
            it->second = sg_make_pipeline(desc);
            return it->second;
        }

        struct Step {
            uint32_t draw;
            Mode mode;
            int number;
        };

        void applyRects(const RecordedDraw& draw, const Group& group){
            const Rect4& v = draw.viewport;
            if (v.set) sg_apply_viewport(v.x, v.y, v.width, v.height, v.originTopLeft);
            else sg_apply_viewport(0, 0, group.width, group.height, true);
            const Rect4& s = draw.scissor;
            if (s.set) sg_apply_scissor_rect(s.x, s.y, s.width, s.height, s.originTopLeft);
            else sg_apply_scissor_rect(0, 0, group.width, group.height, true);
        }

        // One pass over the steps; false when the frame has no room for it (its counts mean nothing)
        bool drawPass(const Group& group, const std::vector<Step>& steps, bool clearsDepth, bool keepsDepth){
            uint64_t uniformBytes = 0;
            for (const Step& step : steps)
                for (const Block& block : r.draws[step.draw].blocks)
                    uniformBytes += SokolSystem::uniformBlockBytes(block.size);
            if (!SokolSystem::reserveReplayUniforms(uniformBytes))
                return false;
            if (!target.isCreated() || targetWidth != group.width || targetHeight != group.height){
                if (target.isCreated())
                    target.destroyFramebuffer();
                FramebufferDesc desc;
                desc.width = targetWidth = group.width;
                desc.height = targetHeight = group.height;
                desc.color = full ? ColorFormat::RGBA32F : ColorFormat::RGBA16F;
                desc.minFilter = desc.magFilter = TextureFilter::NEAREST;
                desc.label = "draw coverage";
                if (!target.createFramebuffer(desc)){
                    for (const Step& step : steps)
                        failed[r.draws[step.draw].shader] = "its counting target could not be made";
                    return true;
                }
            }
            CameraRender camera;
            camera.setLabel("draw coverage");
            camera.setColorActions(LoadAction::CLEAR, StoreAction::STORE, Vector4(0, 0, 0, 0));
            camera.setDepthStencilActions(clearsDepth ? LoadAction::CLEAR : LoadAction::LOAD, StoreAction::STORE, group.clearDepth, group.clearStencil);
            bool room = true;
            camera.startRenderPass(&target);
            for (const Step& step : steps){
                const RecordedDraw& draw = r.draws[step.draw];
                const sg_pipeline pipeline = pipelineFor(draw, step.mode, step.number, keepsDepth);
                if (sg_query_pipeline_state(pipeline) != SG_RESOURCESTATE_VALID){
                    failed[draw.shader] = "its counting pipeline could not be made";
                    continue;
                }
                sg_apply_pipeline(pipeline);
                applyRects(draw, group);
                const bool binds = draw.bindings != NONE;
                if (!SokolSystem::fitsReplayDescriptors(binds)){
                    room = false;
                    break;
                }
                if (binds)
                    sg_apply_bindings(&r.bindings[draw.bindings]);
                for (int slot = 0; slot < SG_MAX_UNIFORMBLOCK_BINDSLOTS; slot++){
                    const Block& block = draw.blocks[slot];
                    if (block.size > 0)
                        sg_apply_uniforms(slot, {&r.uniforms[block.offset], block.size});
                }
                if (draw.extended) sg_draw_ex(draw.base, draw.elements, draw.instances, draw.baseVertex, draw.baseInstance);
                else sg_draw(draw.base, draw.elements, draw.instances);
            }
            camera.endRenderPass();
            return room;
        }

        // the target's texels, four floats each
        template <typename Visit>
        bool readTarget(const std::vector<Step>& steps, const Visit& visit){
            std::vector<uint8_t> bytes;
            std::string error;
            if (!FrameReadback::readTexture(target.getColorTexture(), targetWidth, targetHeight, full ? 16 : 8, bytes, &error)){
                for (const Step& step : steps)
                    failed[r.draws[step.draw].shader] = "its counts could not be read back: " + error;
                return false;
            }
            const size_t texels = (size_t)targetWidth * targetHeight;
            float texel[CHANNELS];
            for (size_t t = 0; t < texels; t++){
                if (full){
                    std::memcpy(texel, &bytes[t * 16], 16);
                }else{
                    uint16_t halves[CHANNELS];
                    std::memcpy(halves, &bytes[t * 8], 8);
                    for (int c = 0; c < CHANNELS; c++)
                        texel[c] = halfToFloat(halves[c]);
                }
                visit(texel);
            }
            return true;
        }

        // false when the frame has no room for more
        bool countGroup(const Group& group){
            if (group.width <= 0 || group.height <= 0)
                return true;
            // the opaque draws, in the frame's order, over a cleared depth
            std::vector<Step> opaque;
            std::vector<uint32_t> blended;   // the shaders that blend and are counted, in order
            bool numbers = false;
            // A blended draw that writes depth hides later ones, and a stencil changes from draw to draw:
            // each count then draws the whole group again in the frame's own order
            bool inOrder = false;
            for (uint32_t d : group.draws){
                const RecordedDraw& draw = r.draws[d];
                const PipelineInfo& info = pipelineInfo(r, draw.pipeline);
                inOrder = inOrder || info.desc.stencil.enabled || (info.blended && info.desc.depth.write_enabled);
                if (!info.blended && info.writesColor){
                    // one that is not counted takes the pixels off the shader behind it: number 0
                    const bool counting = counts(draw.shader);
                    opaque.push_back({d, Mode::Number, counting ? (int)draw.shader + 1 : 0});
                    numbers = numbers || counting;
                }else if (!info.blended || info.writesStencil){
                    opaque.push_back({d, Mode::Lay, 0});
                }
                if (!info.blended || !info.writesColor)
                    continue;
                if (counts(draw.shader) && std::find(blended.begin(), blended.end(), draw.shader) == blended.end())
                    blended.push_back(draw.shader);
            }
            bool depthLaid = false;
            if (numbers || (!opaque.empty() && !blended.empty() && !inOrder)){
                if (!drawPass(group, opaque, true, false))
                    return false;
                depthLaid = true;
                if (numbers){
                    std::vector<double> seen(r.result.shaders.size() + 1, 0.0);
                    if (readTarget(opaque, [&seen](const float* texel){
                            // number 0 is the frame's own shader's colour times 0: not a number where it wrote none
                            if (!std::isfinite(texel[0]) || !std::isfinite(texel[1])) return;
                            const size_t number = (size_t)(std::lround(texel[0]) + std::lround(texel[1]) * ID_BASE);
                            if (number < seen.size()) seen[number] += 1.0;
                        })){
                        for (size_t s = 0; s < r.result.shaders.size(); s++)
                            if (counts(s)) r.result.shaders[s].fragments += seen[s + 1];
                    }
                    std::set<uint32_t> done;
                    for (const Step& step : opaque)
                        if (step.number > 0 && done.insert(r.draws[step.draw].shader).second) counted[r.draws[step.draw].shader]++;
                }
            }
            for (size_t first = 0; first < blended.size(); first += CHANNELS){
                const size_t last = std::min(first + CHANNELS, blended.size());
                std::vector<Step> steps;
                for (uint32_t d : group.draws){
                    const RecordedDraw& draw = r.draws[d];
                    const PipelineInfo& info = pipelineInfo(r, draw.pipeline);
                    const auto channel = std::find(blended.begin() + (long)first, blended.begin() + (long)last, draw.shader);
                    if (info.blended && info.writesColor && channel != blended.begin() + (long)last)
                        steps.push_back({d, Mode::Count, (int)(channel - (blended.begin() + (long)first))});
                    else if (inOrder)
                        steps.push_back({d, Mode::Lay, 0});
                }
                if (!drawPass(group, steps, inOrder || !depthLaid, inOrder))
                    return false;
                for (size_t b = first; b < last; b++)
                    counted[blended[b]]++;
                double sums[CHANNELS] = {};
                float most[CHANNELS] = {};
                if (!readTarget(steps, [&sums, &most](const float* texel){
                        for (int c = 0; c < CHANNELS; c++){
                            sums[c] += texel[c];
                            most[c] = std::max(most[c], texel[c]);
                        }
                    }))
                    continue;
                for (size_t b = first; b < last; b++){
                    r.result.shaders[blended[b]].fragments += sums[b - first];
                    if (!full && most[b - first] >= HALF_LIMIT)
                        saturated.insert(blended[b]);
                }
            }
            return true;
        }
    };

}

void DrawCoverage::request(const DrawCoverageRequest& request){
    Recorder& r = recorder();
    stopRecording(r);
    r.clearFrame();
    r.request = request;
    r.result = DrawCoverageResult();
    if (!sg_isvalid()){
        r.result.error = "There is no graphics device.";
        return;
    }
    // the draws' GameObjects are named while the draw list records
    SystemRender::leaseDrawList(2);
    installHooks(r);
    r.recording = true;
}

bool DrawCoverage::isRecording(){
    return recorder().recording;
}

DrawCoverageResult DrawCoverage::takeResult(){
    Recorder& r = recorder();
    if (r.recording){
        cancel();
        r.result.error = "No frame was drawn.";
    }
    return std::exchange(r.result, DrawCoverageResult());
}

void DrawCoverage::cancel(){
    Recorder& r = recorder();
    stopRecording(r);
    r.clearFrame();
    r.request = DrawCoverageRequest();
}

void DrawCoverage::beforeCommit(){
    Recorder& r = recorder();
    if (!r.recording)
        return;
    stopRecording(r);
    Counter(r).run();
    // the depth and shadow passes' shaders are none of the frame's shaders
    std::vector<DrawCoverageShader> shaders;
    for (size_t s = 0; s < r.result.shaders.size(); s++){
        const DrawCoverageShader& shader = r.result.shaders[s];
        if (r.kinds[s] != Kind::LeftOut && shader.draws > 0 && !r.request.done.count(shader.shader))
            shaders.push_back(shader);
    }
    r.result.shaders = std::move(shaders);
    if (r.result.shaders.empty() && r.request.done.empty())
        r.result.error = "The frame drew nothing.";
    r.clearFrame();
    r.request = DrawCoverageRequest();
}

#else

void DrawCoverage::request(const DrawCoverageRequest&){}
bool DrawCoverage::isRecording(){ return false; }
DrawCoverageResult DrawCoverage::takeResult(){ return DrawCoverageResult(); }
void DrawCoverage::cancel(){}
void DrawCoverage::beforeCommit(){}

#endif
