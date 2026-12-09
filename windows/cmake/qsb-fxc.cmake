# Run as: cmake -DQSB=<qsb> -DLOCKS=<folder> -P qsb-fxc.cmake -- <qsb arguments>
# (QsbWithoutTimeout.cmake). Without -c this is qsb itself. With -c, qsb
# runs as always, but at most two at a time (fxc on lens_bokeh takes 13.5 s
# alone and went past qsb's 30 s next to the rest of a parallel build), and
# a pack that still holds HLSL source afterwards (fxc timed out) is made
# again, up to three times; then the build fails instead of shipping a
# kernel that Direct3D compiles at every start.
set(args "")
set(after FALSE)
math(EXPR last "${CMAKE_ARGC} - 1")
foreach(i RANGE 1 ${last})
    if(after)
        list(APPEND args "${CMAKE_ARGV${i}}")
    elseif(CMAKE_ARGV${i} STREQUAL "--")
        set(after TRUE)
    endif()
endforeach()

list(FIND args "-c" fxc_at)
list(FIND args "-o" out_at)
if(fxc_at EQUAL -1 OR out_at EQUAL -1)
    execute_process(COMMAND "${QSB}" ${args} RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "qsb failed (${result})")
    endif()
    return()
endif()
math(EXPR out_value "${out_at} + 1")
list(GET args ${out_value} out)
list(GET args -1 source)

# one of two slots
file(MAKE_DIRECTORY "${LOCKS}")
set(slot "")
while(NOT slot)
    foreach(n 1 2)
        file(LOCK "${LOCKS}/fxc-${n}.lock" GUARD PROCESS TIMEOUT 0 RESULT_VARIABLE locked)
        if(locked EQUAL 0)
            set(slot ${n})
            break()
        endif()
    endforeach()
    if(NOT slot)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 0.5)
    endif()
endwhile()

foreach(attempt 1 2 3)
    execute_process(COMMAND "${QSB}" ${args} RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "qsb failed (${result}) on ${source}")
    endif()
    execute_process(COMMAND "${QSB}" -d "${out}" OUTPUT_VARIABLE dump RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "qsb could not read ${out}")
    endif()
    if(NOT dump MATCHES "Shader [0-9]+: HLSL")
        return()
    endif()
    message(STATUS "fxc did not finish ${source} within qsb's 30 s (attempt ${attempt}); again")
endforeach()
message(FATAL_ERROR "fxc did not compile ${source} within qsb's 30 s in three attempts: "
                    "the app would compile it at every start")
