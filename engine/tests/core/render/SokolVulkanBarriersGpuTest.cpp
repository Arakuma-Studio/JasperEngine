// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A pass that clears one face, layer or level of an image must not let the driver drop the others
// (engine/libs/sokol/PATCHES.md, "Discard whole images only on Vulkan"). Mesa's software driver keeps
// them either way, so the pixels cannot show it: this reads the barrier sokol records.

#include "GpuEnvironment.h"

#include "System.h"
#include "render/SystemRender.h"
#include "sokol_gfx.h"

#include <gtest/gtest.h>

#include <vector>

// (not on Windows, where the loader's import library already defines the function)
#if defined(SOKOL_VULKAN) && !defined(_WIN32)
    #include <vulkan/vulkan.h>
    #define JASPER_VK_BARRIER_TEST 1
#endif

namespace SokolVulkanBarriersGpuTest_cpp {

using namespace jasperengine;

#if defined(JASPER_VK_BARRIER_TEST)
namespace {

    std::vector<VkImageMemoryBarrier2>* recordedBarriers = nullptr;

}

// sokol calls this one instead of the Vulkan loader's: it notes the barriers and passes them on
extern "C" VKAPI_ATTR void VKAPI_CALL vkCmdPipelineBarrier2(VkCommandBuffer commandBuffer, const VkDependencyInfo* info){
    static const auto forward = [](){
        const sg_environment environment = System::instance().getSokolEnvironment();
        VkDevice device = reinterpret_cast<VkDevice>(const_cast<void*>(environment.vulkan.device));
        return reinterpret_cast<PFN_vkCmdPipelineBarrier2>(vkGetDeviceProcAddr(device, "vkCmdPipelineBarrier2"));
    }();
    if (recordedBarriers)
        recordedBarriers->insert(recordedBarriers->end(), info->pImageMemoryBarriers, info->pImageMemoryBarriers + info->imageMemoryBarrierCount);
    forward(commandBuffer, info);
}

namespace {

    struct DiscardCase {
        const char* name;
        sg_image_type type;
        int slices;
        int levels;
        bool depth;
        // the part the second pass clears
        int slice;
        int level;
        bool mayDiscard;
    };

    // the layout the barrier of a pass that clears one part of `image` starts from
    VkImageLayout layoutBeforeClear(sg_image image, const DiscardCase& c, int slice, int level){
        sg_view_desc desc = {};
        sg_image_view_desc& attachment = c.depth ? desc.depth_stencil_attachment : desc.color_attachment;
        attachment.image = image;
        attachment.slice = slice;
        attachment.mip_level = level;
        const sg_view view = sg_make_view(&desc);
        EXPECT_EQ(sg_query_view_state(view), SG_RESOURCESTATE_VALID);
        sg_pass pass = {};
        pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
        pass.action.colors[0].store_action = SG_STOREACTION_STORE;
        pass.action.depth.load_action = SG_LOADACTION_CLEAR;
        pass.action.depth.store_action = SG_STOREACTION_STORE;
        (c.depth ? pass.attachments.depth_stencil : pass.attachments.colors[0]) = view;
        std::vector<VkImageMemoryBarrier2> barriers;
        recordedBarriers = &barriers;
        sg_begin_pass(&pass);
        recordedBarriers = nullptr;
        sg_end_pass();
        SystemRender::commit();
        sg_destroy_view(view);
        EXPECT_EQ(barriers.size(), 1u);
        return barriers.empty() ? VK_IMAGE_LAYOUT_MAX_ENUM : barriers[0].oldLayout;
    }

}

TEST(SokolVulkanBarriersGpu, AClearOfOnePartOfAnImageKeepsTheRest){
    JASPER_REQUIRE_GPU();
    const DiscardCase cases[] = {
        {"a cube's face", SG_IMAGETYPE_CUBE, 6, 1, false, 1, 0, false},
        {"an array's layer", SG_IMAGETYPE_ARRAY, 2, 1, false, 1, 0, false},
        {"a depth array's layer", SG_IMAGETYPE_ARRAY, 2, 1, true, 1, 0, false},
        {"a mip level", SG_IMAGETYPE_2D, 1, 2, false, 0, 1, false},
        // nothing else to lose: the driver may skip keeping the old contents
        {"a whole image", SG_IMAGETYPE_2D, 1, 1, false, 0, 0, true},
        {"a whole depth image", SG_IMAGETYPE_2D, 1, 1, true, 0, 0, true},
    };
    for (const DiscardCase& c : cases){
        SCOPED_TRACE(c.name);
        sg_image_desc desc = {};
        desc.type = c.type;
        desc.width = 16;
        desc.height = 16;
        desc.num_slices = c.slices;
        desc.num_mipmaps = c.levels;
        desc.pixel_format = c.depth ? SG_PIXELFORMAT_DEPTH : SG_PIXELFORMAT_RGBA8;
        desc.usage.color_attachment = !c.depth;
        desc.usage.depth_stencil_attachment = c.depth;
        desc.label = "vulkan-discard";
        const sg_image image = sg_make_image(&desc);
        ASSERT_EQ(sg_query_image_state(image), SG_RESOURCESTATE_VALID);
        EXPECT_EQ(layoutBeforeClear(image, c, 0, 0), VK_IMAGE_LAYOUT_UNDEFINED) << "nothing drawn yet: there is no layout to keep";
        const VkImageLayout before = layoutBeforeClear(image, c, c.slice, c.level);
        EXPECT_EQ(before, c.mayDiscard ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        sg_destroy_image(image);
    }
}

#endif

}  // namespace SokolVulkanBarriersGpuTest_cpp
