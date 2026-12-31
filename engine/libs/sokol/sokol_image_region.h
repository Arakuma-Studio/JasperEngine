#ifndef JASPER_SOKOL_IMAGE_REGION_H
#define JASPER_SOKOL_IMAGE_REGION_H

// Writes rectangles of an image in place of the whole of it (PATCHES.md, "Region updates").
// Included after sokol_gfx.h; implemented in sokol.cpp, where sokol's state is visible.

#include <stddef.h>

typedef struct sgj_image_region {
    int x, y, width, height;    // texels, row 0 the first row of the image's data
    size_t offset;              // of its rows in the data block, a multiple of 16
} sgj_image_region;

// The regions of a 2D image of one level made with usage.region_update, in one submission: their
// rows are tightly packed at each region's offset in data. Outside a pass only; what is drawn
// after the call sees them, and a frame the GPU still draws does not. Vulkan takes data from the
// frame's stream staging buffer. False when nothing was written: inside a pass, not such an image,
// a region outside it, no room.
extern "C" bool sgj_update_image_regions(sg_image image, const sgj_image_region* regions, int count, const void* data, size_t size);

#endif
