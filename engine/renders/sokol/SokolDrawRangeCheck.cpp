// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "SokolDrawRangeCheck.h"

#if JASPERENGINE_DRAW_RANGE_CHECK

#include "sokol_gfx.h"
#include "Log.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

using namespace jasperengine;

namespace {

    struct RangeCheckBuffer{
        uint64_t size = 0;
        bool index = false;
        std::string label;
        // an index buffer's bytes as uploaded (what the draws' indices are read from)
        std::vector<uint8_t> bytes;
    };

    struct RangeCheckImage{
        uint64_t mip0Bytes = 0;  // 0: a format or type not checked
        int mips = 1;
        int width = 0;
        int height = 0;
        int pixelBytes = 0;
        std::string label;
    };

    struct RangeCheckSlot{
        bool used = false;
        bool perInstance = false;
        int stride = 0;
        int stepRate = 1;
        int attrEnd = 0;  // the end of the last byte an element's attributes read
        std::string attrs; // "location@offset" of each attribute it feeds (the log)
    };

    struct RangeCheckPipeline{
        RangeCheckSlot slots[SG_MAX_VERTEXBUFFER_BINDSLOTS];
        int indexBytes = 0;  // 0: not indexed
        std::string label;
        std::string layout;  // every slot's stride and attributes (the log)
    };

    struct RangeCheckState{
        std::mutex mutex;
        std::unordered_map<uint32_t, RangeCheckBuffer> buffers;
        std::unordered_map<uint32_t, RangeCheckImage> images;
        // the vertex inputs (locations) each shader declares; none known: every one
        std::unordered_map<uint32_t, uint32_t> shaderInputs;
        // the GLSL names of each shader's vertex inputs (the log)
        std::unordered_map<uint32_t, std::vector<std::string>> shaderInputNames;
        std::unordered_map<uint32_t, RangeCheckPipeline> pipelines;
        uint32_t pipeline = 0;
        sg_bindings bindings = {};
        bool bindingsKnown = false;
        std::string pass;
        uint32_t ownerEntity = 0;
        std::string ownerName;
        std::atomic<uint64_t> violations{0};
    };

    RangeCheckState& rangeCheckState(){
        static RangeCheckState* state = new RangeCheckState();
        return *state;
    }

    int rangeCheckVertexFormatBytes(sg_vertex_format format){
        switch (format){
        case SG_VERTEXFORMAT_FLOAT: case SG_VERTEXFORMAT_INT: case SG_VERTEXFORMAT_UINT: return 4;
        case SG_VERTEXFORMAT_FLOAT2: case SG_VERTEXFORMAT_INT2: case SG_VERTEXFORMAT_UINT2: return 8;
        case SG_VERTEXFORMAT_FLOAT3: case SG_VERTEXFORMAT_INT3: case SG_VERTEXFORMAT_UINT3: return 12;
        case SG_VERTEXFORMAT_FLOAT4: case SG_VERTEXFORMAT_INT4: case SG_VERTEXFORMAT_UINT4: return 16;
        case SG_VERTEXFORMAT_BYTE4: case SG_VERTEXFORMAT_BYTE4N: case SG_VERTEXFORMAT_UBYTE4: case SG_VERTEXFORMAT_UBYTE4N:
        case SG_VERTEXFORMAT_SHORT2: case SG_VERTEXFORMAT_SHORT2N: case SG_VERTEXFORMAT_USHORT2: case SG_VERTEXFORMAT_USHORT2N:
        case SG_VERTEXFORMAT_INT10_N2: case SG_VERTEXFORMAT_UINT10_N2: case SG_VERTEXFORMAT_HALF2: return 4;
        case SG_VERTEXFORMAT_SHORT4: case SG_VERTEXFORMAT_SHORT4N: case SG_VERTEXFORMAT_USHORT4: case SG_VERTEXFORMAT_USHORT4N:
        case SG_VERTEXFORMAT_HALF4: return 8;
        default: return 0;
        }
    }

    // the uncompressed formats an update is checked for (others: 0, not checked)
    int rangeCheckPixelBytes(sg_pixel_format format){
        switch (format){
        case SG_PIXELFORMAT_R8: return 1;
        case SG_PIXELFORMAT_RG8: case SG_PIXELFORMAT_R16F: case SG_PIXELFORMAT_R16: return 2;
        case SG_PIXELFORMAT_RGBA8: case SG_PIXELFORMAT_SRGB8A8: case SG_PIXELFORMAT_BGRA8: case SG_PIXELFORMAT_R32F:
        case SG_PIXELFORMAT_RG16F: return 4;
        case SG_PIXELFORMAT_RGBA16F: case SG_PIXELFORMAT_RG32F: return 8;
        case SG_PIXELFORMAT_RGBA32F: return 16;
        default: return 0;
        }
    }

    const char* rangeCheckLabel(const std::string& label){
        return label.empty() ? "(no label)" : label.c_str();
    }

    // counts one; the first ones are logged in full (the caller holds the mutex)
    void rangeCheckViolation(RangeCheckState& state, const std::string& what){
        const uint64_t count = ++state.violations;
        if (count <= SokolDrawRangeCheck::LOGGED_VIOLATIONS){
            Log::error("[DrawRangeCheck] #%llu %s; pass '%s', last entity %u '%s'\n", (unsigned long long)count, what.c_str(),
                       state.pass.c_str(), state.ownerEntity, state.ownerName.c_str());
        }else if (count == SokolDrawRangeCheck::LOGGED_VIOLATIONS + 1 || (count & (count - 1)) == 0){
            Log::error("[DrawRangeCheck] %llu violations so far (only the first %llu are logged in full)\n",
                       (unsigned long long)count, (unsigned long long)SokolDrawRangeCheck::LOGGED_VIOLATIONS);
        }
    }

    // the largest index of `count` indices at byte `start`, false when they are not all in the bytes
    bool rangeCheckMaxIndex(const RangeCheckBuffer& buffer, uint64_t start, uint64_t count, int indexBytes, uint32_t& maxIndex){
        maxIndex = 0;
        if (start + count * (uint64_t)indexBytes > buffer.bytes.size())
            return false;
        const uint8_t* at = buffer.bytes.data() + start;
        for (uint64_t i = 0; i < count; i++){
            uint32_t value = 0;
            if (indexBytes == 2){
                uint16_t v16;
                std::memcpy(&v16, at + i * 2, 2);
                value = v16;
            }else{
                std::memcpy(&value, at + i * 4, 4);
            }
            maxIndex = std::max(maxIndex, value);
        }
        return true;
    }

#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    std::string rangeCheckText(const char* format, ...){
        char text[2048];
        va_list args;
        va_start(args, format);
        vsnprintf(text, sizeof(text), format, args);
        va_end(args);
        return text;
    }

}

void SokolDrawRangeCheck::onMakeBuffer(uint32_t buffer, const sg_buffer_desc* desc){
    if (buffer == SG_INVALID_ID || !desc)
        return;
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    RangeCheckBuffer& record = state.buffers[buffer];
    record = RangeCheckBuffer();
    record.size = desc->size ? desc->size : desc->data.size;
    record.index = desc->usage.index_buffer;
    record.label = desc->label ? desc->label : "";
    if (record.index){
        record.bytes.assign((size_t)record.size, 0);
        if (desc->data.ptr && desc->data.size)
            std::memcpy(record.bytes.data(), desc->data.ptr, std::min<size_t>(desc->data.size, record.bytes.size()));
    }
}

void SokolDrawRangeCheck::onDestroyBuffer(uint32_t buffer){
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.buffers.erase(buffer);
}

void SokolDrawRangeCheck::onUpdateBuffer(uint32_t buffer, const sg_range* data){
    if (!data)
        return;
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    auto it = state.buffers.find(buffer);
    if (it == state.buffers.end())
        return;
    RangeCheckBuffer& record = it->second;
    if (data->size > record.size){
        rangeCheckViolation(state, rangeCheckText("update of %zu bytes into buffer %u '%s' of %llu bytes", data->size, buffer,
                                                  rangeCheckLabel(record.label), (unsigned long long)record.size));
    }
    if (record.index && data->ptr)
        std::memcpy(record.bytes.data(), data->ptr, std::min<size_t>(data->size, record.bytes.size()));
}

void SokolDrawRangeCheck::onAppendBuffer(uint32_t buffer, const sg_range* data, int offset){
    if (!data || offset < 0)
        return;
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    auto it = state.buffers.find(buffer);
    if (it == state.buffers.end())
        return;
    RangeCheckBuffer& record = it->second;
    // sokol drops an append past the end but still returns its offset: a draw from it reads past
    if ((uint64_t)offset + data->size > record.size){
        rangeCheckViolation(state, rangeCheckText("append of %zu bytes at %d into buffer %u '%s' of %llu bytes (dropped by sokol, its offset returned)",
                                                  data->size, offset, buffer, rangeCheckLabel(record.label), (unsigned long long)record.size));
        return;
    }
    if (record.index && data->ptr)
        std::memcpy(record.bytes.data() + offset, data->ptr, data->size);
}

void SokolDrawRangeCheck::onMakeImage(uint32_t image, const sg_image_desc* desc){
    if (image == SG_INVALID_ID || !desc)
        return;
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    RangeCheckImage& record = state.images[image];
    record = RangeCheckImage();
    record.label = desc->label ? desc->label : "";
    // 2D images of the plain formats only (an array's, a cube's or a compressed one's size is not checked)
    if (desc->type != _SG_IMAGETYPE_DEFAULT && desc->type != SG_IMAGETYPE_2D)
        return;
    record.pixelBytes = rangeCheckPixelBytes(desc->pixel_format);
    record.width = desc->width;
    record.height = desc->height;
    record.mips = std::max(desc->num_mipmaps, 1);
    record.mip0Bytes = (uint64_t)std::max(desc->width, 0) * (uint64_t)std::max(desc->height, 0) * (uint64_t)record.pixelBytes;
}

void SokolDrawRangeCheck::onDestroyImage(uint32_t image){
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.images.erase(image);
}

void SokolDrawRangeCheck::onUpdateImage(uint32_t image, const sg_image_data* data){
    if (!data)
        return;
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    auto it = state.images.find(image);
    if (it == state.images.end() || it->second.mip0Bytes == 0)
        return;
    const RangeCheckImage& record = it->second;
    // the backend reads width x height texels of each mip whatever the size says
    for (int mip = 0; mip < std::min(record.mips, (int)SG_MAX_MIPMAPS); mip++){
        const uint64_t expected = (uint64_t)std::max(record.width >> mip, 1) * (uint64_t)std::max(record.height >> mip, 1) * (uint64_t)record.pixelBytes;
        if (data->mip_levels[mip].size < expected){
            rangeCheckViolation(state, rangeCheckText("update of image %u '%s' mip %d with %zu bytes, the %dx%d mip reads %llu", image,
                                                      rangeCheckLabel(record.label), mip, data->mip_levels[mip].size,
                                                      std::max(record.width >> mip, 1), std::max(record.height >> mip, 1), (unsigned long long)expected));
            return;
        }
    }
}

void SokolDrawRangeCheck::onMakeShader(uint32_t shader, const sg_shader_desc* desc){
    if (shader == SG_INVALID_ID || !desc)
        return;
    uint32_t inputs = 0;
    for (int i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++){
        const sg_shader_vertex_attr& attr = desc->attrs[i];
        if (attr.glsl_name || attr.hlsl_sem_name || attr.base_type != SG_SHADERATTRBASETYPE_UNDEFINED)
            inputs |= 1u << i;
    }
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.shaderInputs[shader] = inputs;
    std::vector<std::string>& names = state.shaderInputNames[shader];
    names.assign(SG_MAX_VERTEX_ATTRIBUTES, std::string());
    for (int i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++){
        if (desc->attrs[i].glsl_name)
            names[(size_t)i] = desc->attrs[i].glsl_name;
    }
}

void SokolDrawRangeCheck::onDestroyShader(uint32_t shader){
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.shaderInputs.erase(shader);
    state.shaderInputNames.erase(shader);
}

void SokolDrawRangeCheck::onMakePipeline(uint32_t pipeline, const sg_pipeline_desc* desc){
    if (pipeline == SG_INVALID_ID || !desc)
        return;
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    uint32_t inputs = 0xFFFFFFFFu;
    auto shader = state.shaderInputs.find(desc->shader.id);
    if (shader != state.shaderInputs.end() && shader->second != 0)
        inputs = shader->second;
    RangeCheckPipeline record;
    record.label = desc->label ? desc->label : "";
    record.indexBytes = desc->index_type == SG_INDEXTYPE_UINT16 ? 2 : (desc->index_type == SG_INDEXTYPE_UINT32 ? 4 : 0);
    // as sokol resolves the layout (_sg_pipeline_desc_defaults): offsets computed when every one is 0
    bool autoOffsets = true;
    for (int i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++){
        if (desc->layout.attrs[i].offset != 0)
            autoOffsets = false;
    }
    int autoOffset[SG_MAX_VERTEXBUFFER_BINDSLOTS] = {};
    for (int i = 0; i < SG_MAX_VERTEX_ATTRIBUTES; i++){
        const sg_vertex_attr_state& attr = desc->layout.attrs[i];
        const int bytes = rangeCheckVertexFormatBytes(attr.format);
        // sokol (its defaults and the GL backend) stops at the first unset attribute: the ones
        // after it are not fed
        if (bytes == 0)
            break;
        if (attr.buffer_index < 0 || attr.buffer_index >= SG_MAX_VERTEXBUFFER_BINDSLOTS)
            continue;
        const int offset = autoOffsets ? autoOffset[attr.buffer_index] : attr.offset;
        autoOffset[attr.buffer_index] += bytes;
        // an input the shader does not declare is not fetched
        if (!(inputs & (1u << i)))
            continue;
        RangeCheckSlot& slot = record.slots[attr.buffer_index];
        slot.used = true;
        slot.attrEnd = std::max(slot.attrEnd, offset + bytes);
        std::string name;
        auto names = state.shaderInputNames.find(desc->shader.id);
        if (names != state.shaderInputNames.end() && !names->second[(size_t)i].empty())
            name = ":" + names->second[(size_t)i];
        slot.attrs += (slot.attrs.empty() ? "" : " ") + std::to_string(i) + name + "@" + std::to_string(offset) + (autoOffsets ? "(auto)" : "");
    }
    for (int b = 0; b < SG_MAX_VERTEXBUFFER_BINDSLOTS; b++){
        RangeCheckSlot& slot = record.slots[b];
        const sg_vertex_buffer_layout_state& layout = desc->layout.buffers[b];
        slot.stride = layout.stride ? layout.stride : autoOffset[b];
        slot.perInstance = layout.step_func == SG_VERTEXSTEP_PER_INSTANCE;
        slot.stepRate = std::max(layout.step_rate, 1);
    }
    for (int b = 0; b < SG_MAX_VERTEXBUFFER_BINDSLOTS; b++){
        const RangeCheckSlot& slot = record.slots[b];
        if (slot.used)
            record.layout += (record.layout.empty() ? "" : "; ") + std::string("slot ") + std::to_string(b) + " stride " + std::to_string(slot.stride) +
                             (slot.perInstance ? " per instance" : "") + ": " + slot.attrs;
    }
    state.pipelines[pipeline] = record;
}

void SokolDrawRangeCheck::onDestroyPipeline(uint32_t pipeline){
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.pipelines.erase(pipeline);
}

void SokolDrawRangeCheck::onBeginPass(const sg_pass* pass){
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.pass = (pass && pass->label) ? pass->label : "";
    state.bindingsKnown = false;
    state.pipeline = 0;
}

void SokolDrawRangeCheck::onApplyPipeline(uint32_t pipeline){
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.pipeline = pipeline;
}

void SokolDrawRangeCheck::onApplyBindings(const sg_bindings* bindings){
    if (!bindings)
        return;
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.bindings = *bindings;
    state.bindingsKnown = true;
}

void SokolDrawRangeCheck::onDraw(int baseElement, int numElements, int numInstances){
    if (numElements <= 0 || numInstances <= 0 || baseElement < 0)
        return;
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (!state.bindingsKnown)
        return;
    auto pip = state.pipelines.find(state.pipeline);
    if (pip == state.pipelines.end())
        return;
    const RangeCheckPipeline& pipeline = pip->second;
    const sg_bindings& bind = state.bindings;

    // the largest vertex the draw reads
    uint64_t lastVertex = (uint64_t)baseElement + (uint64_t)numElements - 1;
    if (pipeline.indexBytes){
        auto ib = state.buffers.find(bind.index_buffer.id);
        if (ib == state.buffers.end())
            return;
        const uint64_t start = (uint64_t)std::max(bind.index_buffer_offset, 0) + (uint64_t)baseElement * (uint64_t)pipeline.indexBytes;
        const uint64_t end = start + (uint64_t)numElements * (uint64_t)pipeline.indexBytes;
        if (end > ib->second.size){
            rangeCheckViolation(state, rangeCheckText("draw of %d %d-bit indices from %d reads bytes %llu-%llu of index buffer %u '%s' of %llu; pipeline %u '%s'",
                                                      numElements, pipeline.indexBytes * 8, baseElement, (unsigned long long)start,
                                                      (unsigned long long)end, bind.index_buffer.id, rangeCheckLabel(ib->second.label),
                                                      (unsigned long long)ib->second.size, state.pipeline, rangeCheckLabel(pipeline.label)));
            return;
        }
        uint32_t maxIndex = 0;
        if (!rangeCheckMaxIndex(ib->second, start, (uint64_t)numElements, pipeline.indexBytes, maxIndex))
            return;
        lastVertex = maxIndex;
    }

    for (int b = 0; b < SG_MAX_VERTEXBUFFER_BINDSLOTS; b++){
        const RangeCheckSlot& slot = pipeline.slots[b];
        if (!slot.used)
            continue;
        auto vb = state.buffers.find(bind.vertex_buffers[b].id);
        if (vb == state.buffers.end())
            continue;
        const uint64_t last = slot.perInstance ? ((uint64_t)numInstances - 1) / (uint64_t)slot.stepRate : lastVertex;
        const uint64_t needed = (uint64_t)std::max(bind.vertex_buffer_offsets[b], 0) + last * (uint64_t)slot.stride + (uint64_t)slot.attrEnd;
        if (needed > vb->second.size){
            rangeCheckViolation(state, rangeCheckText("draw (base %d, %d elements, %d instances) reads %llu bytes of %s buffer %u '%s' of %llu at slot %d "
                                                      "(offset %d, stride %d, %s %llu, attributes %s); pipeline %u '%s' [%s]",
                                                      baseElement, numElements, numInstances, (unsigned long long)needed,
                                                      slot.perInstance ? "instance" : "vertex", bind.vertex_buffers[b].id,
                                                      rangeCheckLabel(vb->second.label), (unsigned long long)vb->second.size, b,
                                                      bind.vertex_buffer_offsets[b], slot.stride, slot.perInstance ? "last instance" : "last vertex",
                                                      (unsigned long long)last, slot.attrs.c_str(), state.pipeline, rangeCheckLabel(pipeline.label), pipeline.layout.c_str()));
            return;
        }
    }
}

void SokolDrawRangeCheck::onReadback(uint32_t glTexture, int width, int height, int textureWidth, int textureHeight){
    if ((int64_t)textureWidth * textureHeight <= (int64_t)width * height)
        return;
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    rangeCheckViolation(state, rangeCheckText("readback of GL texture %u as %dx%d: the texture is %dx%d, glGetTexImage writes past the destination",
                                              glTexture, width, height, textureWidth, textureHeight));
}

void SokolDrawRangeCheck::setOwner(uint32_t entity, const std::string& name){
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.ownerEntity = entity;
    state.ownerName = name;
}

uint64_t SokolDrawRangeCheck::getViolations(){
    return rangeCheckState().violations.load();
}

void SokolDrawRangeCheck::reset(){
    RangeCheckState& state = rangeCheckState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.buffers.clear();
    state.images.clear();
    state.shaderInputs.clear();
    state.pipelines.clear();
    state.pipeline = 0;
    state.bindingsKnown = false;
    state.pass.clear();
    state.ownerEntity = 0;
    state.ownerName.clear();
    state.violations = 0;
}

#endif // JASPERENGINE_DRAW_RANGE_CHECK
