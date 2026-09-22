cmake_minimum_required(VERSION 3.16)

project(nfsmw_psvita VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_VITA "Build the PS Vita executable" OFF)
option(NFSMW_VITA_GPU
    "Use the optional vita2d RenderBackend for the drive screen" OFF)
set(NFSMW_MENU_VEHICLE "BMWM3GTRE46" CACHE STRING
    "Vehicle directory used by the original frontend showroom")

if(BUILD_VITA)
    include("${VITASDK}/share/vita.cmake" REQUIRED)
endif()

include(cmake/Runtime.cmake)

if(BUILD_VITA)
    set(NFSMW_MENU_VEHICLE "BMWM3GTRE46" CACHE STRING
        "Vehicle directory used by the original frontend showroom")

    add_executable(nfsmw_vita
        src/vita/main.cpp
        src/app/application.cpp
        src/platform/vita/video.cpp
    )

    if(NFSMW_VITA_GPU)
        target_sources(nfsmw_vita PRIVATE
            src/platform/vita/render_backend.cpp)
        target_compile_definitions(nfsmw_vita PRIVATE NFSMW_VITA_GPU=1)
    endif()

    target_include_directories(nfsmw_vita PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )

    target_compile_definitions(nfsmw_vita PRIVATE
        NFSMW_MENU_VEHICLE_DIRECTORY=\"${NFSMW_MENU_VEHICLE}\"
    )

    # VitaSDK ships FFmpeg as ARM static archives rather than Vita module
    # stubs. Keep the SDK's target library directory on the link search path.
    target_link_directories(nfsmw_vita PRIVATE
        "${VITASDK}/arm-vita-eabi/lib"
    )

    target_compile_options(nfsmw_vita PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -fno-exceptions
        -fno-rtti
    )

    target_link_libraries(nfsmw_vita PRIVATE
        nfsmw_render
        nfsmw_world
        nfsmw_drive
        nfsmw_drive_runtime
        nfsmw_app_runtime
        SceLibKernel_stub
        SceDisplay_stub
        SceCtrl_stub
        SceAudio_stub
        avformat
        avcodec
        swresample
        avutil
        mp3lame
        stdc++
        pthread
        m
    )

    if(NFSMW_VITA_GPU)
        target_link_libraries(nfsmw_vita PRIVATE vita2d)
    endif()

    # This creates the Vita executable used by VitaShell. VPK packaging stays
    # separate until the display/input smoke test has been confirmed.
    vita_create_self(eboot.bin nfsmw_vita)

    # Optional package target. It keeps large game data outside the VPK and
    # creates a sibling nfsmw/ directory for manual installation at ux0:.
    set(NFSMW_GAME_ROOT "" CACHE PATH
        "Linux path to the user's legal NFSMW data directory")
    set(NFSMW_PACKAGE_ROOT "${CMAKE_BINARY_DIR}/nfsmw-vita-package" CACHE PATH
        "Output directory for the VPK and external nfsmw/ data")
    set(NFSMW_COPY_MODE "minimal" CACHE STRING
        "External data to package: minimal or all")
    set_property(CACHE NFSMW_COPY_MODE PROPERTY STRINGS minimal drive all)
    set(NFSMW_WORLD_PACK_ROOT "" CACHE PATH
        "Optional generated NFWI/NFWT world pack to copy to nfsmw/WORLD")
    set(NFSMW_WORLD_TEXTURE_ROOT "" CACHE PATH
        "Optional generated NFTP texture pack to copy to nfsmw/WORLD/TEXTURES")
    set(NFSMW_PLAYER_VEHICLE_ROOT "" CACHE PATH
        "Optional generated NFCT/NFAW player vehicle directory")
    set(NFSMW_EVENT_CATALOG_ROOT "" CACHE PATH
        "Optional generated NFE1 event catalog directory")
    set(NFSMW_POLICE_ROOT "" CACHE PATH
        "Optional generated NFCT/NFAW police vehicle directory")
    if(NFSMW_GAME_ROOT)
        add_custom_target(nfsmw_vita_package
            COMMAND ${CMAKE_COMMAND} -E env
                "NFSMW_COPY_MODE=${NFSMW_COPY_MODE}"
                "NFSMW_MENU_VEHICLE=${NFSMW_MENU_VEHICLE}"
                "NFSMW_WORLD_PACK_ROOT=${NFSMW_WORLD_PACK_ROOT}"
                "NFSMW_WORLD_TEXTURE_ROOT=${NFSMW_WORLD_TEXTURE_ROOT}"
                "NFSMW_PLAYER_VEHICLE_ROOT=${NFSMW_PLAYER_VEHICLE_ROOT}"
                "NFSMW_EVENT_CATALOG_ROOT=${NFSMW_EVENT_CATALOG_ROOT}"
                "NFSMW_POLICE_ROOT=${NFSMW_POLICE_ROOT}"
                bash
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/package_vita.sh"
                "${NFSMW_GAME_ROOT}"
                "${CMAKE_BINARY_DIR}"
                "${NFSMW_PACKAGE_ROOT}"
            DEPENDS eboot.bin-self
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            COMMENT "Creating NFSMW Vita VPK and external data directory"
            VERBATIM
        )
    endif()
else()
    enable_testing()

    add_library(nfsmw_core STATIC
        src/core/asset_formats.cpp
        src/core/bchunk.cpp
        src/core/huff.cpp
        src/core/jdlz.cpp
        src/core/stream_cache.cpp
        src/core/texture_formats.cpp
    )

    target_include_directories(nfsmw_core
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/include
    )

    add_executable(nfsmw_asset_probe
        tools/asset_probe.cpp
    )

    target_link_libraries(nfsmw_asset_probe PRIVATE nfsmw_core)

    add_executable(nfsmw_jdlz_test
        tools/jdlz_test.cpp
    )

    target_link_libraries(nfsmw_jdlz_test PRIVATE nfsmw_core)

    add_executable(nfsmw_jdlz_scan
        tools/jdlz_scan.cpp
    )

    target_link_libraries(nfsmw_jdlz_scan PRIVATE nfsmw_core)

    add_executable(nfsmw_frontend_probe
        tools/frontend_probe.cpp
    )

    target_link_libraries(nfsmw_frontend_probe PRIVATE nfsmw_core)

    add_executable(nfsmw_frontend_extract
        tools/frontend_extract.cpp
    )

    target_link_libraries(nfsmw_frontend_extract PRIVATE nfsmw_core)

    add_executable(nfsmw_fng_probe
        tools/fng_probe.cpp
    )

    add_executable(nfsmw_fng_objects_probe
        tools/fng_objects_probe.cpp
    )

    add_executable(nfsmw_fng_layout_probe
        tools/fng_layout_probe.cpp
    )

    add_executable(nfsmw_fng_message_probe
        tools/fng_message_probe.cpp
    )

    add_executable(nfsmw_bchunk_scan
        tools/bchunk_scan.cpp
    )

    target_link_libraries(nfsmw_bchunk_scan PRIVATE nfsmw_core)

    add_executable(nfsmw_resource_index
        tools/resource_index.cpp
    )

    target_link_libraries(nfsmw_resource_index PRIVATE nfsmw_core)

    add_executable(nfsmw_resource_read
        tools/resource_read.cpp
    )

    target_link_libraries(nfsmw_resource_read PRIVATE nfsmw_core)

    add_executable(nfsmw_stream_cache_test
        tools/stream_cache_test.cpp
    )

    target_link_libraries(nfsmw_stream_cache_test PRIVATE nfsmw_core)

    add_executable(nfsmw_tpk_probe
        tools/tpk_probe.cpp
    )

    target_link_libraries(nfsmw_tpk_probe PRIVATE nfsmw_core)

    add_executable(nfsmw_huff_test
        tools/huff_test.cpp
    )

    target_link_libraries(nfsmw_huff_test PRIVATE nfsmw_core)

    add_executable(nfsmw_texture_format_test
        tools/texture_format_test.cpp
    )

    target_link_libraries(nfsmw_texture_format_test PRIVATE nfsmw_core)

    add_executable(nfsmw_world_texture_pack_probe
        tools/world_texture_pack_probe.cpp
    )
    target_link_libraries(nfsmw_world_texture_pack_probe PRIVATE nfsmw_render)

    add_executable(nfsmw_vp6_probe
        tools/vp6_probe.cpp
    )

    add_executable(nfsmw_world_assets_probe
        tools/world_assets_probe.cpp
    )

    add_executable(nfsmw_original_world_index
        tools/original_world_index.cpp
    )

    add_executable(nfsmw_original_frontend_probe
        tools/original_frontend_probe.cpp
    )
    target_link_libraries(nfsmw_original_frontend_probe PRIVATE nfsmw_assets)

    add_executable(nfsmw_world_pack_probe
        tools/world_pack_probe.cpp
    )
    target_link_libraries(nfsmw_world_pack_probe PRIVATE nfsmw_world nfsmw_platform)

    add_executable(nfsmw_original_world_runtime_smoke
        tools/original_world_runtime_smoke.cpp
    )
    target_link_libraries(nfsmw_original_world_runtime_smoke
        PRIVATE nfsmw_world nfsmw_drive_runtime)

    add_executable(nfsmw_drive_screen_smoke
        tools/drive_screen_smoke.cpp
    )
    target_link_libraries(nfsmw_drive_screen_smoke
        PRIVATE nfsmw_app_runtime)

    add_executable(nfsmw_render_tests
        tests/render_tests.cpp
    )

    target_link_libraries(nfsmw_render_tests PRIVATE nfsmw_render nfsmw_world nfsmw_drive nfsmw_drive_runtime)
    add_test(NAME render_pipeline COMMAND nfsmw_render_tests)
endif()
