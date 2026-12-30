# One Slang entry point to Metal, for the build (CMakeLists.txt):
#   cmake -DSLANGC=<slangc> -DIN=<x.slang> -DOUT=<x.metal> -DNAME=<x> -DINC=<dir> -P slang.cmake
# slangc writes the Metal; this wraps everything before the entry point in a namespace of its own (sm64ds_<NAME>),
# since every file has helpers of the same names (dims_0, ...) and the files are linked into one library.
# (Warnings off: 39029, no Vulkan binding given -- not yet; 39001, "overlap" of a buffer and a texture slot -- separate
# in Metal. The build checks nothing else about slots: compare the generated signatures, gen/slang/*.metal.)
execute_process(COMMAND "${SLANGC}" "${IN}" -target metal -matrix-layout-row-major -I "${INC}"
                        -warnings-disable 39029,39001 -o "${OUT}.raw"
                RESULT_VARIABLE res OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT res EQUAL 0)
    message(FATAL_ERROR "slangc ${IN}:\n${out}${err}")
endif()
if(err)
    message("${err}")
endif()
file(READ "${OUT}.raw" text)
string(FIND "${text}" "using namespace metal;" u)
if(u EQUAL -1)
    message(FATAL_ERROR "slang.cmake: no 'using namespace metal;' in ${OUT}.raw")
endif()
math(EXPR u "${u} + 22")   # (past "using namespace metal;")
set(at -1)
foreach(stage kernel vertex fragment)
    string(FIND "${text}" "\n[[${stage}]]" s)
    if(NOT s EQUAL -1 AND (at EQUAL -1 OR s LESS at))
        set(at ${s})
    endif()
endforeach()
if(at EQUAL -1)
    message(FATAL_ERROR "slang.cmake: no entry point in ${OUT}.raw")
endif()
string(SUBSTRING "${text}" 0 ${u} head)
math(EXPR n "${at} - ${u}")
string(SUBSTRING "${text}" ${u} ${n} body)
string(SUBSTRING "${text}" ${at} -1 tail)
file(WRITE "${OUT}.tmp" "${head}\nnamespace sm64ds_${NAME} {\n${body}\n}  // namespace sm64ds_${NAME}\nusing namespace sm64ds_${NAME};${tail}")
execute_process(COMMAND ${CMAKE_COMMAND} -E copy_if_different "${OUT}.tmp" "${OUT}")
file(REMOVE "${OUT}.tmp")
