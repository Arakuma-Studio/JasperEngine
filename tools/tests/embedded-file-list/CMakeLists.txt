# The engine's shader embedding step over the directory in SHADERLIB_DIR (see run.cmake).
cmake_minimum_required(VERSION 3.20)
project(embedded_file_list LANGUAGES NONE)

set(engine ${CMAKE_CURRENT_LIST_DIR}/../../../engine)
include(${engine}/cmake/JasperEnginePaths.cmake)
set(header ${CMAKE_CURRENT_BINARY_DIR}/shaderlib.h)
file(GLOB_RECURSE shaders CONFIGURE_DEPENDS ${SHADERLIB_DIR}/*.vert)
jasperengine_file_list(shader_list ${header}.files ${shaders})
add_custom_command(
    OUTPUT ${header}
    COMMAND ${CMAKE_COMMAND} -DSHADERLIB_DIR=${SHADERLIB_DIR} -DOUTPUT=${header} -P ${engine}/libs/shadercompiler/embed_shaderlib.cmake
    COMMAND ${CMAKE_COMMAND} -E echo "embedded"
    DEPENDS ${shaders} ${shader_list}
)
add_custom_target(embed ALL DEPENDS ${header})
