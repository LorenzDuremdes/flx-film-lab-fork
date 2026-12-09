# Qt's qsb gives fxc 30 seconds per kernel. Past that it prints "timed out"
# and stores the kernel's HLSL source instead of DXBC, without failing the
# build. Direct3D then compiles that kernel each time the app starts, and the
# first picture waits for it (lens_bokeh: 13 s at every start in 2.3.0.1's
# first build; fxc takes 13.5 s on it alone on Lorenz's PC, 29 s in a
# parallel build, and over 30 s even alone on GitHub's Windows runner).
#
# On Windows, Qt6::qsb is pointed at a wrapper (qsb-fxc.cmake) that compiles
# each kernel's HLSL with the real fxc first, without a limit, and then runs
# qsb -c as always, with a stand-in fxc (fxc-from-cache.c) that hands qsb
# that DXBC at once. qsb itself puts the DXBC in the pack (with the binding
# map Direct3D needs), and the pack is what qsb -c makes with a fast fxc.
if(NOT WIN32 OR NOT TARGET Qt6::qsb)
    return()
endif()
find_program(FLX_FXC fxc)
get_target_property(flx_qsb_configs Qt6::qsb IMPORTED_CONFIGURATIONS)
set(flx_real_qsb "")
foreach(config IN LISTS flx_qsb_configs ITEMS "")
    if(config)
        get_target_property(location Qt6::qsb IMPORTED_LOCATION_${config})
    else()
        get_target_property(location Qt6::qsb IMPORTED_LOCATION)
    endif()
    if(location)
        set(flx_real_qsb "${location}")
        break()
    endif()
endforeach()
if(NOT FLX_FXC OR NOT flx_real_qsb)
    message(WARNING "fxc or qsb not found: qsb's own 30 s limit for fxc stays")
    return()
endif()
set(flx_fake_dir "${CMAKE_CURRENT_BINARY_DIR}/fxc-from-cache")
file(MAKE_DIRECTORY "${flx_fake_dir}")
try_compile(flx_fake_built "${CMAKE_CURRENT_BINARY_DIR}/fxc-from-cache-build"
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/fxc-from-cache.c"
    COPY_FILE "${flx_fake_dir}/fxc.exe"
    OUTPUT_VARIABLE flx_fake_log)
if(NOT flx_fake_built)
    message(WARNING "could not build fxc-from-cache: qsb's own 30 s limit for fxc stays\n${flx_fake_log}")
    return()
endif()
set(flx_qsb_wrapper "${CMAKE_CURRENT_BINARY_DIR}/qsb-fxc.cmd")
file(TO_NATIVE_PATH "${CMAKE_COMMAND}" flx_cmake_native)
file(WRITE "${flx_qsb_wrapper}"
    "@\"${flx_cmake_native}\" \"-DQSB=${flx_real_qsb}\" \"-DFXC=${FLX_FXC}\" \"-DFAKE=${flx_fake_dir}\" "
    "-P \"${CMAKE_CURRENT_LIST_DIR}/qsb-fxc.cmake\" -- %*\r\n"
    "@exit /b %ERRORLEVEL%\r\n")
foreach(config IN LISTS flx_qsb_configs)
    set_target_properties(Qt6::qsb PROPERTIES IMPORTED_LOCATION_${config} "${flx_qsb_wrapper}")
endforeach()
set_target_properties(Qt6::qsb PROPERTIES IMPORTED_LOCATION "${flx_qsb_wrapper}")
message(STATUS "qsb: kernels compiled by fxc without qsb's 30 s limit (${FLX_FXC})")
