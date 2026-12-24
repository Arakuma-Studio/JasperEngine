# Paths in globs: a folder named with [ ] * or ? (an export into "My Game [v1]", a user cache below
# such a user name) would otherwise be read as a glob pattern, and the glob would find nothing.
# jasperengine_glob_escape(<out> <path>) puts each of those characters in a class of its own
# ("[" -> "[[]", "]" -> "[]]"; CMake's glob reads a "]" first in a class as the character).
include_guard(GLOBAL)

function(jasperengine_glob_escape out path)
    string(REGEX REPLACE "([][*?])" "[\\1]" escaped "${path}")
    set(${out} "${escaped}" PARENT_SCOPE)
endfunction()

# A step that embeds a glob's files doesn't run again when one is deleted: nothing left is newer than its
# output. jasperengine_file_list(<out> <list file> <file>...) sets <out> to <list file>, which holds the
# files' names and is written only when they change: put it in the step's DEPENDS beside the files.
function(jasperengine_file_list out list_file)
    string(REPLACE ";" "\n" names "${ARGN}")
    set(written "")
    if(EXISTS "${list_file}")
        file(READ "${list_file}" written)
    endif()
    if(NOT EXISTS "${list_file}" OR NOT "${written}" STREQUAL "${names}")
        file(WRITE "${list_file}" "${names}")
    endif()
    set(${out} "${list_file}" PARENT_SCOPE)
endfunction()
