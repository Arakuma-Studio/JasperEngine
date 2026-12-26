# Where Box2D's contact solver is built with SIMD, and where it must stay scalar (engine/libs/box2d/README.jasper.md):
# configures the vendored library with the variables each target's toolchain sets and reads the solver's own
# compile command. The host's compiler stands in for the target's: nothing is compiled.
#
#   cmake -P tools/tests/box2d-simd/run.cmake
cmake_minimum_required(VERSION 3.20)

# under build/ (git-ignored) of the working directory
set(scratch ${CMAKE_CURRENT_BINARY_DIR}/build/box2d-simd)
file(REMOVE_RECURSE ${scratch})
get_filename_component(box2d ${CMAKE_CURRENT_LIST_DIR}/../../../engine/libs/box2d ABSOLUTE)
file(WRITE ${scratch}/source/CMakeLists.txt "cmake_minimum_required(VERSION 3.20)\nproject(box2d_simd C)\nadd_subdirectory(${box2d} box2d)\n")

# expect(<name> <the solver's define> <the web's simd128 flags> <cache arguments...>): ON or OFF each
function(expect name define flags)
    execute_process(COMMAND ${CMAKE_COMMAND} -S ${scratch}/source -B ${scratch}/build --fresh -G "Unix Makefiles"
                            -DCMAKE_EXPORT_COMPILE_COMMANDS=ON ${ARGN}
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "box2d-simd: ${name}: the configure failed: ${output}")
    endif()
    file(STRINGS ${scratch}/build/compile_commands.json command REGEX "\"command\".*contact_solver\\.c")
    if(NOT command)
        message(FATAL_ERROR "box2d-simd: ${name}: no compile command of contact_solver.c")
    endif()
    foreach(check "define;-DBOX2D_ENABLE_SIMD" "flags;-msimd128" "flags;-msse2")
        list(GET check 0 expected)
        list(GET check 1 option)
        string(FIND "${command}" "${option}" at)
        if((at EQUAL -1) EQUAL "${${expected}}")
            message(FATAL_ERROR "box2d-simd: ${name}: ${option} must be ${${expected}}: ${command}")
        endif()
    endforeach()
    message(STATUS "box2d-simd: ${name}: SIMD ${define}")
endfunction()

expect("desktop" 1 0)
expect("switched off" 0 0 -DBOX2D_ENABLE_SIMD=OFF)
expect("Android arm64-v8a" 1 0 -DANDROID_ABI=arm64-v8a)
expect("Android x86_64" 1 0 -DANDROID_ABI=x86_64)
# built with -mfpu=fp-armv8, without NEON
expect("Android armeabi-v7a" 0 0 -DANDROID_ABI=armeabi-v7a)
expect("web" 1 1 -DEMSCRIPTEN=1)
expect("web, JASPERENGINE_WASM_SIMD=ON" 1 1 -DEMSCRIPTEN=1 -DJASPERENGINE_WASM_SIMD=ON)
# a browser without simd128 loads no module that has any of it
expect("web, JASPERENGINE_WASM_SIMD=OFF" 0 0 -DEMSCRIPTEN=1 -DJASPERENGINE_WASM_SIMD=OFF)
file(REMOVE_RECURSE ${scratch})
