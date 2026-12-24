# Builds the project next to this file, deletes one of the shaders it embeds and builds again: the
# header must lose it, and a build after no change must not embed again.
#
#   cmake -P tools/tests/embedded-file-list/run.cmake
cmake_minimum_required(VERSION 3.20)

# under build/ (git-ignored) of the working directory
set(scratch ${CMAKE_CURRENT_BINARY_DIR}/build/embedded-file-list)
file(REMOVE_RECURSE ${scratch})
foreach(name IN ITEMS kept deleted)
    file(WRITE ${scratch}/shaderlib/${name}.vert "void main() {}\n")
endforeach()

function(run out)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "embedded-file-list: ${ARGN} failed: ${output}")
    endif()
    set(${out} "${output}" PARENT_SCOPE)
endfunction()

function(expect_header when kept deleted)
    file(READ ${scratch}/build/shaderlib.h header)
    foreach(name IN ITEMS kept deleted)
        string(FIND "${header}" "\"${name}.vert\"" at)
        if((at EQUAL -1) EQUAL "${${name}}")
            message(FATAL_ERROR "embedded-file-list: ${when}: ${name}.vert in the header is not ${${name}}")
        endif()
    endforeach()
endfunction()

run(output ${CMAKE_COMMAND} -S ${CMAKE_CURRENT_LIST_DIR} -B ${scratch}/build -DSHADERLIB_DIR=${scratch}/shaderlib)
run(output ${CMAKE_COMMAND} --build ${scratch}/build)
expect_header("first build" 1 1)

run(output ${CMAKE_COMMAND} --build ${scratch}/build)
if(output MATCHES "embedded\n")
    message(FATAL_ERROR "embedded-file-list: a build after no change embedded the files again: ${output}")
endif()

file(REMOVE ${scratch}/shaderlib/deleted.vert)
run(output ${CMAKE_COMMAND} --build ${scratch}/build)
expect_header("after deleting a shader" 1 0)
message(STATUS "embedded-file-list: a deleted file leaves the header, and no change embeds nothing")
file(REMOVE_RECURSE ${scratch})
