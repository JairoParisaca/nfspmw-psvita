# The same resource readers and renderer compile on the host and on Vita.
# Only the file/log adapter changes. Do not include SDK headers above this layer.
if(BUILD_VITA)
    add_library(nfsmw_platform STATIC src/platform/vita/file.cpp)
    target_link_libraries(nfsmw_platform PUBLIC SceLibKernel_stub)
else()
    add_library(nfsmw_platform STATIC src/platform/host/file.cpp)
endif()
target_include_directories(nfsmw_platform PUBLIC ${PROJECT_SOURCE_DIR}/include)

add_library(nfsmw_assets STATIC
    src/assets/binary_io.cpp
    src/assets/localization.cpp
    src/assets/fng_parser.cpp
    src/assets/global_textures.cpp
    src/assets/vehicle_textures.cpp
    src/assets/frontend_textures.cpp
    src/assets/world_textures.cpp
    src/assets/font_metrics.cpp
    src/assets/frontend_packages.cpp
    src/assets/navigation.cpp
    src/assets/resource_service.cpp
    src/assets/vehicle_paths.cpp
)
target_include_directories(nfsmw_assets PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(nfsmw_assets PUBLIC nfsmw_platform)

add_library(nfsmw_render STATIC
    src/render/geometry_loader.cpp
    src/render/menu_materials.cpp
    src/render/menu_scene.cpp
    src/render/frontend_images.cpp
    src/render/frontend_ui.cpp
    src/render/frontend_renderer.cpp
    src/render/software_canvas.cpp
    src/render/software_rasterizer.cpp
    src/render/render_queue.cpp
    src/render/texture_cache.cpp
    src/render/world_texture_pack.cpp
    src/render/world_projection.cpp
    src/render/world_map.cpp
    src/render/world_renderer.cpp
)
target_include_directories(nfsmw_render PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_compile_definitions(nfsmw_render PRIVATE
    NFSMW_MENU_VEHICLE_DIRECTORY="${NFSMW_MENU_VEHICLE}")
target_link_libraries(nfsmw_render PUBLIC nfsmw_assets)

add_library(nfsmw_drive STATIC
    src/drive/vehicle_simulation.cpp
    src/drive/vehicle_contact.cpp
    src/drive/race_route.cpp
    src/drive/race_runtime.cpp
    src/drive/event_catalog.cpp
    src/drive/event_barrier_catalog.cpp
    src/drive/event_barrier_runtime.cpp
    src/drive/career_store.cpp
    src/drive/career_runtime.cpp
    src/drive/pursuit_runtime.cpp
    src/drive/race_opponent_runtime.cpp
    src/drive/race_opponent_grid.cpp
    src/drive/opponent_profile.cpp
    src/drive/traffic_graph.cpp
    src/drive/traffic_simulation.cpp
    src/drive/traffic_vehicle.cpp
)
target_include_directories(nfsmw_drive PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(nfsmw_drive PUBLIC nfsmw_platform)

if(MSVC)
    foreach(target nfsmw_platform nfsmw_assets nfsmw_render nfsmw_drive)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
    endforeach()
else()
    foreach(target nfsmw_platform nfsmw_assets nfsmw_render nfsmw_drive)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endforeach()
endif()

add_library(nfsmw_world STATIC
    src/world/tile_stream.cpp
    src/world/tile_pack.cpp
    src/world/world_runtime.cpp
    src/world/world_scene.cpp
)
target_include_directories(nfsmw_world PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(nfsmw_world PUBLIC nfsmw_platform nfsmw_render)
if(MSVC)
    target_compile_definitions(nfsmw_world PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(nfsmw_world PRIVATE /W4 /utf-8)
else()
    target_compile_options(nfsmw_world PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(nfsmw_drive_runtime STATIC
    src/drive/drive_runtime.cpp
    src/drive/drive_scene.cpp
)
target_include_directories(nfsmw_drive_runtime PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(nfsmw_drive_runtime PUBLIC nfsmw_drive nfsmw_world)
if(MSVC)
    target_compile_definitions(nfsmw_drive_runtime PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(nfsmw_drive_runtime PRIVATE /W4 /utf-8)
else()
    target_compile_options(nfsmw_drive_runtime PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Application-facing drive composition is kept in a platform-neutral library
# so the host build can compile the same Vita entry seam and catch integration
# regressions before a VitaSDK build is available.
add_library(nfsmw_app_runtime STATIC
    src/app/drive_screen.cpp
    src/app/drive_hud.cpp
)
target_include_directories(nfsmw_app_runtime PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(nfsmw_app_runtime PUBLIC nfsmw_drive_runtime)
if(MSVC)
    target_compile_definitions(nfsmw_app_runtime PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(nfsmw_app_runtime PRIVATE /W4 /utf-8)
else()
    target_compile_options(nfsmw_app_runtime PRIVATE -Wall -Wextra -Wpedantic)
endif()
