// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPER_TEST_UNIFORM_AUDIT_H
#define JASPER_TEST_UNIFORM_AUDIT_H

#include "sokol_gfx.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace jasperengine { namespace test {

    // Checks at the graphics API boundary that every draw set each uniform block its shader declares.
    // sokol's own check runs only in a debug build; without it such a draw reads whatever the backend
    // has bound, and the image can still be right.
    class UniformAudit {
    public:
        UniformAudit(){
            sg_trace_hooks hooks = {};
            hooks.user_data = this;
            hooks.apply_pipeline = [](sg_pipeline pipeline, void* data){ static_cast<UniformAudit*>(data)->begin(pipeline); };
            hooks.apply_uniforms = [](int slot, const sg_range*, void* data){ static_cast<UniformAudit*>(data)->applied |= 1u << slot; };
            hooks.draw = [](int, int, int, void* data){ static_cast<UniformAudit*>(data)->check(); };
            hooks.draw_ex = [](int, int, int, int, int, void* data){ static_cast<UniformAudit*>(data)->check(); };
            previous = sg_install_trace_hooks(&hooks);
        }

        ~UniformAudit(){ sg_install_trace_hooks(&previous); }
        UniformAudit(const UniformAudit&) = delete;
        UniformAudit& operator=(const UniformAudit&) = delete;

        size_t draws() const{ return drawCount; }
        size_t incompleteDraws() const{ return incomplete; }
        // the first draw that missed a block
        const std::string& firstIncomplete() const{ return message; }

    private:
        void begin(sg_pipeline pipeline){
            declared = applied = 0;
            const sg_shader_desc shader = sg_query_shader_desc(sg_query_pipeline_desc(pipeline).shader);
            for (int slot = 0; slot < SG_MAX_UNIFORMBLOCK_BINDSLOTS; slot++){
                sizes[slot] = shader.uniform_blocks[slot].size;
                if (shader.uniform_blocks[slot].stage != SG_SHADERSTAGE_NONE)
                    declared |= 1u << slot;
            }
        }

        void check(){
            drawCount++;
            const uint32_t missing = declared & ~applied;
            if (!missing)
                return;
            if (incomplete++ > 0)
                return;
            message = "a draw did not set the uniform block of slot";
            for (int slot = 0; slot < SG_MAX_UNIFORMBLOCK_BINDSLOTS; slot++){
                if (missing & (1u << slot))
                    message += " " + std::to_string(slot) + " (" + std::to_string(sizes[slot]) + " bytes)";
            }
        }

        sg_trace_hooks previous = {};
        uint32_t declared = 0;
        uint32_t applied = 0;
        size_t sizes[SG_MAX_UNIFORMBLOCK_BINDSLOTS] = {};
        size_t drawCount = 0;
        size_t incomplete = 0;
        std::string message;
    };

}}

#endif
