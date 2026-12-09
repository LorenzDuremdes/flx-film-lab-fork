# flx-depth (tools/depth): the program that runs the depth model for the
# lens's depth map. It is the only part that uses ONNX Runtime, and through
# it DirectML, Microsoft's library that runs a model on any Direct3D 12
# graphics card. Both come as Microsoft's own builds from nuget.org, fetched
# once into the build folder and checked against their hashes.
# ONNX Runtime is MIT-licensed. DirectML is not open source: its licence
# allows passing it on with an application. flx-depth is a program of its
# own that the app starts and reads a file from; the app links neither.
set(FLX_ORT_VERSION 1.23.0)
set(FLX_ORT_SHA256 a33ec2382b3c440bab74042a135733bb6e5085f293b908d3997688a58fe307e7)
set(FLX_DIRECTML_VERSION 1.15.4)
set(FLX_DIRECTML_SHA256 4e7cb7ddce8cf837a7a75dc029209b520ca0101470fcdf275c1f49736a3615b9)

function(flx_nuget name version sha256 into)
    set(archive "${CMAKE_CURRENT_BINARY_DIR}/nuget/${name}.${version}.zip")
    if(NOT EXISTS "${into}/.unpacked-${version}")
        message(STATUS "Fetching ${name} ${version}")
        file(DOWNLOAD "https://api.nuget.org/v3-flatcontainer/${name}/${version}/${name}.${version}.nupkg" "${archive}"
             EXPECTED_HASH SHA256=${sha256} TLS_VERIFY ON STATUS status)
        list(GET status 0 code)
        if(NOT code EQUAL 0)
            file(REMOVE "${archive}")
            message(FATAL_ERROR "${name} ${version} could not be fetched from nuget.org (${status}). "
                                "Configure with -DFLX_DEPTH_RUNNER=OFF to build without flx-depth.")
        endif()
        file(REMOVE_RECURSE "${into}")
        file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${into}")
        file(WRITE "${into}/.unpacked-${version}" "")
    endif()
endfunction()

option(FLX_DEPTH_RUNNER "Build flx-depth, which makes the lens's depth maps (fetches ONNX Runtime and DirectML)" ON)
if(WIN32 AND FLX_DEPTH_RUNNER)
    set(FLX_ORT_DIR "${CMAKE_CURRENT_BINARY_DIR}/nuget/onnxruntime")
    set(FLX_DIRECTML_DIR "${CMAKE_CURRENT_BINARY_DIR}/nuget/directml")
    flx_nuget(microsoft.ml.onnxruntime.directml ${FLX_ORT_VERSION} ${FLX_ORT_SHA256} "${FLX_ORT_DIR}")
    flx_nuget(microsoft.ai.directml ${FLX_DIRECTML_VERSION} ${FLX_DIRECTML_SHA256} "${FLX_DIRECTML_DIR}")

    add_executable(flx-depth tools/depth/main.cpp)
    target_include_directories(flx-depth PRIVATE "${FLX_ORT_DIR}/build/native/include")
    target_link_libraries(flx-depth PRIVATE "${FLX_ORT_DIR}/runtimes/win-x64/native/onnxruntime.lib")
    target_compile_definitions(flx-depth PRIVATE NOMINMAX)
    # Their libraries beside the program: Windows carries an older ONNX
    # Runtime and DirectML of its own in System32, and a program's own folder
    # is searched first.
    set(FLX_DEPTH_RUNTIME
        "${FLX_ORT_DIR}/runtimes/win-x64/native/onnxruntime.dll"
        "${FLX_ORT_DIR}/runtimes/win-x64/native/onnxruntime_providers_shared.dll"
        "${FLX_DIRECTML_DIR}/bin/x64-win/DirectML.dll")
    foreach(dll ${FLX_DEPTH_RUNTIME})
        add_custom_command(TARGET flx-depth POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:flx-depth>" VERBATIM)
    endforeach()
    install(TARGETS flx-depth RUNTIME DESTINATION .)
    install(FILES ${FLX_DEPTH_RUNTIME} DESTINATION .)
    install(FILES "${FLX_ORT_DIR}/LICENSE" DESTINATION licenses RENAME "ONNX Runtime - MIT.txt")
    install(FILES "${FLX_ORT_DIR}/ThirdPartyNotices.txt" DESTINATION licenses RENAME "ONNX Runtime - notices.txt")
    install(FILES "${FLX_DIRECTML_DIR}/LICENSE.txt" DESTINATION licenses RENAME "DirectML - Microsoft licence.txt")
    install(FILES "${FLX_DIRECTML_DIR}/ThirdPartyNotices.txt" DESTINATION licenses RENAME "DirectML - notices.txt")
endif()
