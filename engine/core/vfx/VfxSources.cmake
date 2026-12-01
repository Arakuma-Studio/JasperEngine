# Visual Effects (docs/specs/VFX-visual-effects.md). Included by engine/CMakeLists.txt; every file
# of this folder is listed exactly once, in one of two lists:
#
# - JASPERENGINE_VFX_SRCS, the core every build compiles: the `.vfx` document, its codec and
#   migrations, the layer field tables, the path templates and validation, the built-in image
#   paths and the baked sheet reader. Pure data: what the editor, the export and the tests read.
# - JASPERENGINE_VFX_MODULE_SRCS, the `vfx` player module (R58, JASPERENGINE_VFX): the evaluator,
#   the effect asset and instance, the geometry, the ramp and render services. A player built
#   without the module compiles none of it (R57), nor RenderSystem's hooks into it.
#
# Globbed, so a file added here builds without editing CMake: a new file is the module's unless
# it is named in the core list below.

get_filename_component(jasperengineVfxEngineDir "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
file(GLOB_RECURSE JASPERENGINE_VFX_MODULE_SRCS CONFIGURE_DEPENDS RELATIVE ${jasperengineVfxEngineDir}
    ${CMAKE_CURRENT_LIST_DIR}/*.cpp)
set(JASPERENGINE_VFX_SRCS
    core/vfx/VfxBaked.cpp
    core/vfx/VfxCodec.cpp
    core/vfx/VfxDocument.cpp
    core/vfx/VfxDocumentOps.cpp
    core/vfx/VfxLayerFields.cpp
    core/vfx/VfxMigrations.cpp
    core/vfx/VfxPaths.cpp
    core/vfx/VfxPatterns.cpp
)
list(REMOVE_ITEM JASPERENGINE_VFX_MODULE_SRCS ${JASPERENGINE_VFX_SRCS})
list(SORT JASPERENGINE_VFX_MODULE_SRCS)
