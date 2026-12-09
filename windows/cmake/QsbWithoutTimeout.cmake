# Qt's qsb gives fxc 30 seconds per kernel. Past that it prints "timed out"
# and stores the kernel's HLSL source instead of DXBC, without failing the
# build. Direct3D then compiles that kernel each time the app starts, and the
# first picture waits for it (lens_bokeh: 13 s at every start in 2.3.0.1's
# first build, where it took 13.5 s alone and over 30 s next to the rest of
# a parallel build).
#
# On Windows, Qt6::qsb is pointed at a wrapper (qsb-fxc.cmake) that lets
# qsb write the HLSL, then runs fxc itself, with the same arguments qsb
# gives it (/nologo /E main /T cs_5_0) and no time limit, and puts the DXBC
# in the pack in place of the source: the same pack, however busy the build.
if(NOT WIN32 OR NOT TARGET Qt6::qsb)
    return()
endif()
find_program(FLX_FXC fxc)
if(NOT FLX_FXC)
    message(WARNING "fxc not found: qsb's own 30 s limit for fxc stays (a slow kernel may be stored as HLSL source)")
    return()
endif()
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
if(NOT flx_real_qsb)
    message(WARNING "Qt6::qsb has no location: qsb's own 30 s limit for fxc stays")
    return()
endif()
set(flx_qsb_wrapper "${CMAKE_CURRENT_BINARY_DIR}/qsb-fxc.cmd")
file(TO_NATIVE_PATH "${CMAKE_COMMAND}" flx_cmake_native)
file(WRITE "${flx_qsb_wrapper}"
    "@\"${flx_cmake_native}\" \"-DQSB=${flx_real_qsb}\" \"-DFXC=${FLX_FXC}\" -P \"${CMAKE_CURRENT_LIST_DIR}/qsb-fxc.cmake\" -- %*\r\n"
    "@exit /b %ERRORLEVEL%\r\n")
foreach(config IN LISTS flx_qsb_configs)
    set_target_properties(Qt6::qsb PROPERTIES IMPORTED_LOCATION_${config} "${flx_qsb_wrapper}")
endforeach()
set_target_properties(Qt6::qsb PROPERTIES IMPORTED_LOCATION "${flx_qsb_wrapper}")
message(STATUS "qsb runs fxc without a time limit (${FLX_FXC})")
