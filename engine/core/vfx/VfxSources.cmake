# Visual Effects (docs/specs/VFX-visual-effects.md): the `.vfx` document, its codec and migrations,
# the layer field tables, the path templates and the document's validation, and what the later
# milestones add beside them (the evaluator, the runtime, the render paths). Globbed, recursively,
# so each of those adds its files in its own folder without editing CMake. Included by
# engine/CMakeLists.txt.

file(GLOB_RECURSE JASPERENGINE_VFX_SRCS CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_LIST_DIR}/*.cpp)
list(SORT JASPERENGINE_VFX_SRCS)
