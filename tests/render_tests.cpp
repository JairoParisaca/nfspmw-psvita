#include "nfsmw/render/software_rasterizer.hpp"
#include "nfsmw/render/render_queue.hpp"
#include "nfsmw/render/texture_cache.hpp"
#include "nfsmw/render/triangle_budget.hpp"
#include "nfsmw/render/world_projection.hpp"
#include "nfsmw/render/world_map.hpp"
#include "nfsmw/render/world_renderer.hpp"
#include "nfsmw/drive/race_route.hpp"
#include "nfsmw/drive/race_runtime.hpp"
#include "nfsmw/drive/event_barrier_catalog.hpp"
#include "nfsmw/drive/event_barrier_runtime.hpp"
#include "nfsmw/drive/career_store.hpp"
#include "nfsmw/drive/career_runtime.hpp"
#include "nfsmw/drive/drive_runtime.hpp"
#include "nfsmw/drive/pursuit_runtime.hpp"
#include "nfsmw/drive/opponent_profile.hpp"
#include "nfsmw/drive/race_opponent_grid.hpp"
#include "nfsmw/drive/race_opponent_runtime.hpp"
#include "nfsmw/drive/traffic_graph.hpp"
#include "nfsmw/drive/traffic_simulation.hpp"
#include "nfsmw/drive/traffic_vehicle.hpp"
#include "nfsmw/drive/vehicle_contact.hpp"
#include "nfsmw/drive/vehicle_simulation.hpp"
#include "nfsmw/world/tile_pack.hpp"
#include "nfsmw/world/world_runtime.hpp"
#include "nfsmw/world/tile_stream.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::filesystem::path test_work_root() {
    const char* configured = std::getenv("NFSMW_PORT_WORK_ROOT");
    const std::filesystem::path base = configured != nullptr &&
            configured[0] != '\0'
        ? std::filesystem::path(configured)
        : std::filesystem::path("D:\\Pryectos PSVITA\\.nfsmw-work");
    return base / "host-tests";
}

void test_render_queue() {
    nfsmw::render::RenderPrimitive storage[4]{};
    nfsmw::render::RenderQueue queue(storage, 4);
    const nfsmw::render::RenderPrimitive opaque_far{
        {{0, 0, 1}, {1, 0, 1}, {0, 1, 1}}, {}, 0xffffffffu, 2, 1,
        nfsmw::render::RenderPass::Opaque};
    const nfsmw::render::RenderPrimitive opaque_near{
        {{0, 0, 2}, {1, 0, 2}, {0, 1, 2}}, {}, 0xffffffffu, 1, 2,
        nfsmw::render::RenderPass::Opaque};
    const nfsmw::render::RenderPrimitive transparent{
        {{0, 0, 3}, {1, 0, 3}, {0, 1, 3}}, {}, 0xffffffffu, 5, 3,
        nfsmw::render::RenderPass::Transparent};
    const nfsmw::render::RenderPrimitive transparent_far{
        {{0, 0, 4}, {1, 0, 4}, {0, 1, 4}}, {}, 0xffffffffu, 6, 4,
        nfsmw::render::RenderPass::Transparent};
    assert(queue.submit(opaque_far));
    assert(queue.submit(transparent));
    assert(queue.submit(opaque_near));
    assert(queue.submit(transparent_far));
    assert(!queue.submit(opaque_far));
    queue.sort();
    assert(queue.dropped() == 1);
    assert(queue.data()[0].pass == nfsmw::render::RenderPass::Opaque);
    assert(queue.data()[0].material == 1);
    assert(queue.data()[2].pass == nfsmw::render::RenderPass::Transparent);
    assert(queue.data()[2].depth == 4.0f);
    assert(queue.data()[3].depth == 3.0f);

    nfsmw::render::RenderPrimitive invalid = opaque_far;
    invalid.vertices[0].x = std::nanf("");
    queue.clear();
    assert(!queue.submit(invalid));
    assert(queue.dropped() == 1);
}

void test_world_projection() {
    const nfsmw::render::ProjectionParameters projection{};
    nfsmw::render::ScreenVertex screen{};
    assert(nfsmw::render::project_vertex(
        {0.0f, 0.0f, 2.0f, 0.25f, 0.75f}, projection, screen));
    assert(std::fabs(screen.x - 480.0f) < 0.001f);
    assert(std::fabs(screen.y - 272.0f) < 0.001f);
    assert(screen.depth == 2.0f && screen.u == 0.25f && screen.v == 0.75f);

    const nfsmw::render::CameraVertex crossing[3] = {
        {-1.0f, 0.0f, 0.25f}, {1.0f, 0.0f, 2.0f},
        {0.0f, 1.0f, 2.0f}};
    nfsmw::render::CameraVertex clipped[4]{};
    const std::size_t count = nfsmw::render::clip_triangle_near(
        crossing, projection.near_plane, clipped);
    assert(count == 4);
    for (std::size_t i = 0; i < count; ++i) {
        assert(clipped[i].z >= projection.near_plane);
    }
    assert(!nfsmw::render::project_vertex(
        {0.0f, 0.0f, 0.25f, 0.0f, 0.0f}, projection, screen));
    assert(!nfsmw::render::project_vertex(
        {0.0f, 0.0f, 300.0f, 0.0f, 0.0f}, projection, screen));
    assert(nfsmw::render::sphere_visible({0.0f, 0.0f, 12.0f, 1.0f},
                                         projection));
    assert(!nfsmw::render::sphere_visible({-40.0f, 0.0f, 2.0f, 0.1f},
                                          projection));
}

void test_world_map() {
    constexpr unsigned width = 64;
    constexpr unsigned height = 64;
    std::vector<std::uint32_t> pixels(width * height, 0);
    std::vector<float> depth(width * height, -1000.0f);
    const nfsmw::render::MapRoadSegment roads[2] = {
        {{-100.0f, 0.0f}, {100.0f, 0.0f}, 0xffa0a0a0u},
        {{0.0f, -100.0f}, {0.0f, 100.0f}, 0xffa0a0a0u},
    };
    const nfsmw::render::MapMarker marker{
        {0.0f, 0.0f}, 0xffffd000u, 2.0f};
    nfsmw::render::WorldMapView view{};
    view.screen_center_x = 32.0f;
    view.screen_center_y = 32.0f;
    view.screen_width = 64.0f;
    view.screen_height = 64.0f;
    view.zoom = 0.2f;
    const auto stats = nfsmw::render::render_world_map(
        {pixels.data(), depth.data(), width, height, width}, roads, 2,
        &marker, 1, view);
    assert(stats.valid && stats.segments_drawn == 2 && stats.markers_drawn == 1);
    assert(pixels[32 * width + 32] == marker.color);
    assert(depth[32 * width + 32] == -1000.0f);
    view.zoom = std::nanf("");
    assert(!nfsmw::render::render_world_map(
        {pixels.data(), depth.data(), width, height, width}, roads, 2,
        &marker, 1, view).valid);
    view.zoom = 0.2f;
    view.max_segments = 1;
    assert(nfsmw::render::render_world_map(
        {pixels.data(), depth.data(), width, height, width}, roads, 2,
        &marker, 1, view).segments_clipped == 1);
}

struct TextureContext {
    unsigned loads = 0;
    unsigned unloads = 0;
};

struct BackendContext {
    unsigned submitted = 0;
};

struct BatchBackendContext {
    unsigned batches = 0;
    unsigned primitives = 0;
};

bool submit_backend(void* raw,
                    const nfsmw::render::RenderPrimitive& primitive) {
    auto* context = static_cast<BackendContext*>(raw);
    if (context == nullptr || !std::isfinite(primitive.depth)) {
        return false;
    }
    ++context->submitted;
    return true;
}

std::size_t submit_batch_backend(
    void* raw, const nfsmw::render::RenderPrimitive* primitives,
    std::size_t count) {
    auto* context = static_cast<BatchBackendContext*>(raw);
    if (context == nullptr || primitives == nullptr || count == 0) {
        return 0;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(primitives[i].depth)) {
            return 0;
        }
    }
    ++context->batches;
    context->primitives += static_cast<unsigned>(count);
    return count;
}

bool load_texture(void* raw, std::uint32_t id, std::size_t,
                  nfsmw::render::TexturePayload* payload,
                  std::size_t* bytes) {
    auto* context = static_cast<TextureContext*>(raw);
    const std::size_t size = id == 3u ? 4u : 4u;
    void* memory = std::malloc(size);
    if (memory == nullptr) {
        return false;
    }
    ++context->loads;
    *payload = memory;
    *bytes = size;
    return true;
}

void unload_texture(void* raw, nfsmw::render::TexturePayload payload) {
    auto* context = static_cast<TextureContext*>(raw);
    ++context->unloads;
    std::free(payload);
}

void test_texture_cache() {
    nfsmw::render::TextureCacheEntry entries[3]{};
    TextureContext context;
    nfsmw::render::TextureCache cache(
        entries, 3, 8, load_texture, unload_texture, &context);
    cache.begin_frame();
    assert(cache.request(1, 4.0f));
    assert(cache.request(2, 8.0f));
    assert(cache.prepare(2) == 2);
    assert(cache.resident_count() == 2);
    assert(cache.resident_bytes() == 8);
    assert(cache.get(1) != nullptr);

    cache.begin_frame();
    assert(cache.request(3, 1.0f));
    assert(cache.prepare(1) == 1);
    assert(cache.resident(3));
    assert(!cache.resident(2));
    assert(cache.resident_bytes() == 8);
    cache.clear();
    assert(context.loads == context.unloads);

    nfsmw::render::TextureCacheEntry pressure_entries[2]{};
    nfsmw::render::TextureCache pressure_cache(
        pressure_entries, 2, 4, load_texture, unload_texture, &context);
    pressure_cache.begin_frame();
    assert(pressure_cache.request(10, 1.0f));
    assert(pressure_cache.prepare(1) == 1);
    pressure_cache.begin_frame();
    assert(pressure_cache.request(11, 1.0f));
    assert(pressure_cache.prepare(1) == 1);
    pressure_cache.begin_frame();
    assert(pressure_cache.request(12, 1.0f));
    assert(pressure_cache.prepare(1) == 1);
    assert(pressure_cache.resident(12));
    pressure_cache.clear();
}

struct TileContext {
    unsigned loads = 0;
    unsigned unloads = 0;
};

nfsmw::world::TileLoadStatus load_tile(
    void* raw, nfsmw::world::TileCoord coord, std::size_t,
    nfsmw::world::TilePayload* payload, std::size_t* bytes) {
    auto* context = static_cast<TileContext*>(raw);
    if (coord.x == 99) {
        return nfsmw::world::TileLoadStatus::Missing;
    }
    int* value = static_cast<int*>(std::malloc(sizeof(int)));
    if (value == nullptr) {
        return nfsmw::world::TileLoadStatus::Failed;
    }
    *value = coord.x * 1000 + coord.y;
    ++context->loads;
    *payload = value;
    *bytes = sizeof(int);
    return nfsmw::world::TileLoadStatus::Loaded;
}

void unload_tile(void* raw, nfsmw::world::TilePayload payload) {
    auto* context = static_cast<TileContext*>(raw);
    ++context->unloads;
    std::free(payload);
}

void test_tile_stream() {
    nfsmw::world::TileSlot slots[25]{};
    TileContext context;
    nfsmw::world::TileStreamConfig config;
    config.radius = 2;
    config.max_loads_per_update = 1;
    config.byte_capacity = 25u * sizeof(int);
    nfsmw::world::TileStream stream(
        slots, 25, config, load_tile, unload_tile, &context);

    const nfsmw::world::TileUpdateResult initial =
        stream.update({0, 0});
    assert(initial.success && initial.ready && !initial.pending);
    assert(initial.loaded == 25);
    assert(stream.resident_count() == 25);

    const nfsmw::world::TileUpdateResult step = stream.update({1, 0});
    assert(step.success && step.pending && step.loaded == 1);
    for (unsigned i = 0; i < 8 && !stream.update({1, 0}).ready; ++i) {
    }
    assert(stream.resident_count() == 25);
    assert(stream.update({1, 0}).ready);

    const nfsmw::world::TileUpdateResult teleport =
        stream.update({5, 5}, true);
    assert(teleport.success && teleport.ready && teleport.loaded == 25);
    stream.clear();
    assert(context.loads == context.unloads);
}

void test_world_renderer() {
    nfsmw::world::TilePackTriangle triangle{};
    triangle.position[0] = -1.0f;
    triangle.position[1] = 0.0f;
    triangle.position[2] = 1.0f;
    triangle.position[3] = 1.0f;
    triangle.position[4] = 0.0f;
    triangle.position[5] = 1.0f;
    triangle.position[6] = 0.0f;
    triangle.position[7] = 1.0f;
    triangle.position[8] = 1.0f;
    triangle.color = 0xff00a0ffu;
    nfsmw::world::TilePackTile tile{};
    tile.info.world_count = 1;
    tile.world = &triangle;
    tile.bounds_center[2] = 1.0f;
    tile.bounds_radius = 1.0f;
    nfsmw::world::TileSlot slot{};
    slot.loaded = true;
    slot.payload = &tile;

    nfsmw::render::RenderPrimitive queue_storage[8]{};
    nfsmw::render::WorldRenderer renderer(queue_storage, 8, {4});
    constexpr unsigned width = 64;
    constexpr unsigned height = 64;
    std::vector<std::uint32_t> pixels(width * height, 0);
    std::vector<float> depth(width * height, -1000.0f);
    nfsmw::render::ProjectionParameters projection{};
    projection.center_x = 32.0f;
    projection.center_y = 32.0f;
    projection.focal_x = 32.0f;
    projection.focal_y = 32.0f;
    projection.viewport_width = static_cast<float>(width);
    projection.viewport_height = static_cast<float>(height);
    const nfsmw::render::WorldCamera camera{0.0f, -4.0f, 0.0f,
                                            0.0f, 0.0f, projection};
    const nfsmw::render::WorldRenderStats stats = renderer.render(
        {pixels.data(), depth.data(), width, height, width}, &slot, 1,
        camera);
    assert(stats.valid);
    assert(stats.tiles_considered == 1);
    assert(stats.queued_triangles == 1);
    assert(stats.drawn_triangles == 1);
    assert(std::count_if(pixels.begin(), pixels.end(),
                         [](std::uint32_t pixel) { return pixel != 0; }) > 0);

    BackendContext backend_context;
    const nfsmw::render::RenderBackend backend{submit_backend,
                                               &backend_context};
    const nfsmw::render::WorldRenderStats backend_stats = renderer.render(
        {pixels.data(), depth.data(), width, height, width}, &slot, 1,
        camera, nullptr, nullptr, backend);
    assert(backend_stats.valid && backend_stats.queued_triangles == 1 &&
           backend_stats.drawn_triangles == 1 &&
           backend_context.submitted == 1);

    BatchBackendContext batch_context;
    const nfsmw::render::RenderBackend batch_backend{
        nullptr, &batch_context, submit_batch_backend};
    const nfsmw::render::WorldRenderStats batch_stats = renderer.render(
        {pixels.data(), depth.data(), width, height, width}, &slot, 1,
        camera, nullptr, nullptr, batch_backend);
    assert(batch_stats.valid && batch_stats.drawn_triangles == 1 &&
           batch_context.batches == 1 && batch_context.primitives == 1);

    projection.far_plane = 2.0f;
    const nfsmw::render::WorldCamera clipped_camera{0.0f, -4.0f, 0.0f,
                                                    0.0f, 0.0f, projection};
    const nfsmw::render::WorldRenderStats clipped = renderer.render(
        {pixels.data(), depth.data(), width, height, width}, &slot, 1,
        clipped_camera);
    assert(clipped.valid && clipped.tiles_culled == 1 &&
           clipped.queued_triangles == 0);
}

template <typename Value>
void write_binary(std::ofstream& output, const Value& value) {
    output.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void test_tile_pack_reader() {
    const std::filesystem::path root = test_work_root() / "tile_pack";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);

    nfsmw::world::TilePackTriangle world{};
    world.position[0] = -1.0f;
    world.position[1] = 0.0f;
    world.position[2] = 0.0f;
    world.position[3] = 1.0f;
    world.position[4] = 0.0f;
    world.position[5] = 0.0f;
    world.position[6] = 0.0f;
    world.position[7] = 1.0f;
    world.position[8] = 0.0f;
    world.color = 0xff102030u;
    nfsmw::world::TilePackTriangle wall{};
    wall.position[0] = 0.0f;
    wall.position[1] = -2.0f;
    wall.position[2] = -1.0f;
    wall.position[3] = 0.0f;
    wall.position[4] = 2.0f;
    wall.position[5] = -1.0f;
    wall.position[6] = 0.0f;
    wall.position[7] = 0.0f;
    wall.position[8] = 3.0f;
    wall.color = 0xff304050u;
    nfsmw::world::TilePackTriangle road = world;
    road.position[2] = 0.1f;
    const std::uint32_t world_count = 2;
    const std::uint32_t road_count = 1;
    {
        std::ofstream pack(root / "world.nfp", std::ios::binary);
        pack.write("NFWT", 4);
        const std::uint32_t version = 1;
        write_binary(pack, version);
        write_binary(pack, world_count);
        write_binary(pack, road_count);
        write_binary(pack, world);
        write_binary(pack, wall);
        write_binary(pack, road);
    }
    {
        std::ofstream index(root / "world.nfi", std::ios::binary);
        index.write("NFWI", 4);
        const std::uint32_t version = 2;
        const std::uint32_t cell = 128;
        const std::uint32_t count = 1;
        const std::int32_t x = 0;
        const std::int32_t y = 0;
        const std::uint32_t offset = 0;
        write_binary(index, version);
        write_binary(index, cell);
        write_binary(index, count);
        write_binary(index, x);
        write_binary(index, y);
        write_binary(index, world_count);
        write_binary(index, road_count);
        write_binary(index, offset);
    }

    nfsmw::world::TilePackReader reader;
    assert(reader.open(root.string().c_str()));
    assert(reader.header().tile_count == 1);
    assert(reader.find({0, 0}) != nullptr);
    assert(reader.find({1, 0}) == nullptr);
    nfsmw::world::TilePackTile* tile = nullptr;
    std::size_t bytes = 0;
    assert(reader.read_tile({0, 0}, 128, &tile, &bytes));
    assert(tile != nullptr && tile->info.world_count == 2 &&
           tile->info.road_count == 1 && bytes == 120);
    assert(tile->bounds_radius > 0.0f);
    reader.release_tile(tile);
    reader.close();

    nfsmw::world::TileSlot slots[25]{};
    nfsmw::render::RenderPrimitive queue_storage[8]{};
    nfsmw::world::WorldRuntimeConfig runtime_config;
    runtime_config.stream.radius = 2;
    runtime_config.stream.max_loads_per_update = 25;
    runtime_config.stream.byte_capacity = 256;
    runtime_config.render.max_triangles = 4;
    nfsmw::world::WorldRuntime runtime(
        slots, 25, queue_storage, 8, runtime_config);
    assert(runtime.open(root.string().c_str()));
    const auto update = runtime.update({0, 0}, true);
    assert(update.success && update.ready && update.loaded == 1);
    std::vector<std::uint32_t> runtime_pixels(64 * 64, 0);
    std::vector<float> runtime_depth(64 * 64, -1000.0f);
    nfsmw::render::ProjectionParameters runtime_projection{};
    runtime_projection.center_x = 32.0f;
    runtime_projection.center_y = 32.0f;
    runtime_projection.focal_x = 32.0f;
    runtime_projection.focal_y = 32.0f;
    runtime_projection.viewport_width = 64.0f;
    runtime_projection.viewport_height = 64.0f;
    const nfsmw::render::WorldCamera runtime_camera{
        0.0f, -4.0f, -1.0f, 0.0f, 0.0f, runtime_projection};
    const auto runtime_stats = runtime.render(
        {runtime_pixels.data(), runtime_depth.data(), 64, 64, 64},
        runtime_camera);
    assert(runtime_stats.valid && runtime_stats.queued_triangles >= 1);

    // The same resident road payload feeds the portable vehicle integrator.
    // This keeps collision/ground lookup at the world boundary instead of
    // making drive code depend on the tile-pack representation.
    float ground_height = -1.0f;
    assert(runtime.ground(0.0f, 0.2f, 0.0f, &ground_height));
    assert(std::fabs(ground_height - 0.04f) < 0.001f);
    nfsmw::world::WorldContactHit wall_hit{};
    assert(runtime.sweep_contact(-2.0f, 0.0f, 0.0f,
                                 2.0f, 0.0f, 0.0f, 0.85f, &wall_hit));
    assert(wall_hit.collided && wall_hit.normal_x < -0.8f &&
           std::fabs(wall_hit.normal_y) < 0.2f);
    assert(!runtime.sweep_contact(1.0f, 0.0f, 0.0f,
                                  2.0f, 0.0f, 0.0f, 0.85f, &wall_hit));
    nfsmw::world::WorldContactHit camera_hit{};
    assert(runtime.segment_contact(2.0f, 0.0f, 0.5f,
                                   -2.0f, 0.0f, 1.5f, &camera_hit));
    assert(camera_hit.collided && camera_hit.fraction > 0.2f &&
           camera_hit.fraction < 0.8f);
    nfsmw::drive::VehicleState car{};
    const auto driven = nfsmw::drive::VehicleSimulator{}.step(
        car, {1.0f, 0.0f, 0.0f, false, false}, 0.02f,
        nfsmw::world::WorldRuntime::ground_query, &runtime);
    assert(driven.status == nfsmw::drive::VehicleStepStatus::Advanced);
    assert(car.position.y > 0.0f && std::fabs(car.position.z - 0.05f) < 0.001f);
    nfsmw::drive::DriveRuntime drive_runtime(&runtime);
    assert(drive_runtime.start_free_roam({0, 0}));
    const auto drive_frame = drive_runtime.update(
        {1.0f, 0.0f, 0.0f, false, false}, 0.02f, {0, 0});
    assert(drive_frame.status == nfsmw::drive::DriveFrameStatus::Advanced);
    assert(drive_runtime.player() != nullptr &&
           drive_runtime.player()->position.y > 0.0f);
    drive_runtime.stop();
    nfsmw::drive::VehicleState blocked_initial{};
    blocked_initial.position = {-0.8f, 0.2f, 0.04f};
    blocked_initial.yaw = 1.5707963f;
    blocked_initial.speed = 4.0f;
    assert(drive_runtime.start_free_roam({0, 0}, blocked_initial));
    const auto blocked_frame = drive_runtime.update(
        {}, 0.1f, {0, 0});
    assert(blocked_frame.status == nfsmw::drive::DriveFrameStatus::Advanced);
    assert(drive_runtime.player() != nullptr &&
           drive_runtime.player()->position.x < -0.7f &&
           std::fabs(drive_runtime.player()->speed) < 0.1f);
    drive_runtime.stop();
    runtime.close();

    // A shifted offset must invalidate the whole index before any tile is
    // allocated; this guards the bounded reader against malformed packs.
    {
        std::ofstream index(root / "world.nfi",
                            std::ios::binary | std::ios::trunc);
        index.write("NFWI", 4);
        const std::uint32_t version = 2;
        const std::uint32_t cell = 128;
        const std::uint32_t count = 1;
        const std::int32_t x = 0;
        const std::int32_t y = 0;
        const std::uint32_t bad_offset = 4;
        write_binary(index, version);
        write_binary(index, cell);
        write_binary(index, count);
        write_binary(index, x);
        write_binary(index, y);
        write_binary(index, world_count);
        write_binary(index, road_count);
        write_binary(index, bad_offset);
    }
    nfsmw::world::TilePackReader invalid_reader;
    assert(!invalid_reader.open(root.string().c_str()));
    std::filesystem::remove_all(root);
}

bool flat_ground(void*, float x, float y, float, float* z) {
    if (!std::isfinite(x) || !std::isfinite(y) || z == nullptr) {
        return false;
    }
    *z = 0.0f;
    return true;
}

bool missing_ground(void*, float, float, float, float*) { return false; }

void test_vehicle_simulation() {
    nfsmw::drive::VehicleSimulator simulator;
    nfsmw::drive::VehicleState state{};
    const auto first = simulator.step(
        state, {1.0f, 0.0f, 0.0f, false, false}, 0.1f, flat_ground);
    assert(first.status == nfsmw::drive::VehicleStepStatus::Advanced);
    assert(first.substeps == 5 && first.distance > 0.0f &&
           first.signed_distance > 0.0f && state.speed > 0.0f);
    assert(state.position.y > 0.0f && state.position.z == 0.0f);

    const float nitro_before = state.nitro;
    const auto nitro = simulator.step(
        state, {1.0f, 0.0f, 0.2f, false, true}, 0.1f, flat_ground);
    assert(nitro.status == nfsmw::drive::VehicleStepStatus::Advanced);
    assert(nitro.boosting && state.nitro < nitro_before);

    const float x_before = state.position.x;
    const float y_before = state.position.y;
    const auto missing = simulator.step(
        state, {1.0f, 0.0f, 0.0f, false, false}, 0.02f, missing_ground);
    assert(missing.status == nfsmw::drive::VehicleStepStatus::GroundMissing);
    assert(state.speed == 0.0f && state.position.x == x_before &&
           state.position.y == y_before);
    assert(simulator.step(state, {}, 0.3f).status ==
           nfsmw::drive::VehicleStepStatus::InvalidInput);
}

void test_vehicle_contact() {
    nfsmw::drive::VehicleState first{};
    nfsmw::drive::VehicleState second{};
    first.position = {-0.6f, 0.0f, 0.0f};
    second.position = {0.6f, 0.0f, 0.0f};
    first.speed = 8.0f;
    first.yaw = 1.5707963f;
    second.yaw = -1.5707963f;
    const auto result = nfsmw::drive::resolve_vehicle_contact(
        first, second);
    assert(result.collided);
    assert(result.contacts > 0);
    assert(result.impulse > 0.0f);
    assert(first.damage[0] > 0.0f || first.damage[1] > 0.0f ||
           first.damage[2] > 0.0f || first.damage[3] > 0.0f);
    assert(std::isfinite(first.position.x) &&
           std::isfinite(second.position.x));
}

void test_race_route() {
    const std::filesystem::path root = test_work_root() / "race_route";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    {
        std::ofstream route(root / "route.nfr", std::ios::binary);
        route.write("NFR1", 4);
        const std::uint32_t version = 2;
        const std::uint32_t points = 3;
        const std::uint32_t gates = 1;
        write_binary(route, version);
        write_binary(route, points);
        write_binary(route, gates);
        const float params[4] = {0.0f, 10.0f, 3.0f, 20.0f};
        route.write(reinterpret_cast<const char*>(params), sizeof(params));
        const nfsmw::drive::Point3 path[3] = {
            {0.0f, 0.0f, 0.0f}, {100.0f, 0.0f, 0.0f},
            {200.0f, 0.0f, 0.0f}};
        route.write(reinterpret_cast<const char*>(path), sizeof(path));
        const nfsmw::drive::Point3 gate_position{100.0f, 0.0f, 0.0f};
        const float radius = 5.0f;
        const float distance = 100.0f;
        route.write(reinterpret_cast<const char*>(&gate_position),
                    sizeof(gate_position));
        write_binary(route, radius);
        write_binary(route, distance);
    }
    nfsmw::drive::Point3 points[3]{};
    float lengths[3]{};
    nfsmw::drive::RaceGate gates[1]{};
    nfsmw::drive::RaceRoute race(points, 3, lengths, 3, gates, 1);
    assert(race.load((root / "route.nfr").string().c_str()));
    assert(race.total_length() == 200.0f && race.point_count() == 3);
    nfsmw::drive::Point3 sampled{};
    float yaw = 99.0f;
    assert(race.sample(150.0f, sampled, &yaw));
    assert(std::fabs(sampled.x - 150.0f) < 0.001f &&
           std::fabs(yaw - 1.5707963f) < 0.001f);
    nfsmw::drive::Point3 offset_position{150.0f, 3.0f, 0.0f};
    float projected_distance = 0.0f;
    assert(race.project(offset_position, 1.5707963f, 150.0f, 32.0f,
                        projected_distance));
    assert(std::fabs(projected_distance - 150.0f) < 0.01f);
    assert(race.next_gate(50.0f) == race.gate(0));
    assert(race.next_gate(100.0f) == nullptr);

    nfsmw::drive::EventBarrierDescriptor barrier_descriptor{};
    barrier_descriptor.count = 3u;
    barrier_descriptor.spline_ids[0] = 223u;
    barrier_descriptor.spline_ids[1] = 719u;
    barrier_descriptor.spline_ids[2] = 991u;
    barrier_descriptor.active[0] = 1u;
    barrier_descriptor.active[1] = 0u;
    barrier_descriptor.active[2] = 1u;
    nfsmw::drive::EventBarrierRuntime barrier_runtime;
    assert(barrier_runtime.bind(barrier_descriptor, race));
    assert(barrier_runtime.bound() && barrier_runtime.count() == 3u);
    assert(barrier_runtime.active_count() == 2u);
    assert(barrier_runtime.provisional());
    float previous_distance = -1.0f;
    for (std::size_t index = 0; index < barrier_runtime.count(); ++index) {
        const auto* marker = barrier_runtime.marker(index);
        assert(marker != nullptr && marker->spline_id != 0u);
        assert(marker->distance >= previous_distance);
        assert(std::isfinite(marker->position.x) &&
               std::isfinite(marker->position.y) &&
               std::isfinite(marker->position.z) &&
               std::isfinite(marker->yaw));
        previous_distance = marker->distance;
    }
    barrier_runtime.clear();
    assert(!barrier_runtime.bound() && barrier_runtime.count() == 0u);

    nfsmw::drive::EventBarrierDescriptor mapped_descriptor{};
    mapped_descriptor.count = 1u;
    mapped_descriptor.spline_ids[0] = 223u;
    mapped_descriptor.active[0] = 1u;
    mapped_descriptor.route_fraction[0] = 0.25f;
    mapped_descriptor.mapped[0] = 1u;
    assert(barrier_runtime.bind(mapped_descriptor, race));
    assert(!barrier_runtime.provisional());
    assert(barrier_runtime.mapped_count() == 1u);
    assert(std::fabs(barrier_runtime.marker(0)->distance - 50.0f) < 0.01f);
    barrier_runtime.clear();

    {
        std::ofstream route(root / "route_bad.nfr", std::ios::binary);
        route.write("NFR1", 4);
        const std::uint32_t version = 2;
        const std::uint32_t points_count = 3;
        const std::uint32_t gates_count = 1;
        write_binary(route, version);
        write_binary(route, points_count);
        write_binary(route, gates_count);
        const float bad_params[4] = {0.0f, 10.0f, 3.0f, 20.0f};
        route.write(reinterpret_cast<const char*>(bad_params), sizeof(bad_params));
        const nfsmw::drive::Point3 repeated[3] = {
            {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f},
            {200.0f, 0.0f, 0.0f}};
        route.write(reinterpret_cast<const char*>(repeated), sizeof(repeated));
    }
    race.clear();
    assert(!race.load((root / "route_bad.nfr").string().c_str()));

    // Route, vehicle and the ground callback stay separate until this small
    // orchestration layer, which is the seam the future race screen consumes.
    assert(race.load((root / "route.nfr").string().c_str()));
    nfsmw::drive::VehicleState starting_vehicle{};
    starting_vehicle.speed = 72.0f;
    nfsmw::drive::RaceRuntime race_runtime;
    assert(race_runtime.start(race, starting_vehicle));
    assert(race_runtime.state().status == nfsmw::drive::RaceStatus::Running);
    assert(race_runtime.state().elapsed_seconds == 0.0f);
    assert(race_runtime.next_gate() == race.gate(0));
    for (unsigned frame = 0;
         frame < 24 && race_runtime.state().status ==
                             nfsmw::drive::RaceStatus::Running;
         ++frame) {
        const auto update = race_runtime.update(
            {1.0f, 0.0f, 0.0f, false, false}, 0.25f, flat_ground);
        assert(update.status == nfsmw::drive::VehicleStepStatus::Advanced);
    }
    assert(race_runtime.state().elapsed_seconds > 0.0f);
    assert(race_runtime.state().status == nfsmw::drive::RaceStatus::Finished);
    assert(race_runtime.next_gate() == nullptr);

    nfsmw::drive::TrafficRoad traffic_roads[2]{};
    traffic_roads[0].start = {0.0f, 0.0f, 0.0f};
    traffic_roads[0].end = {0.0f, 10.0f, 0.0f};
    traffic_roads[0].next[0] = 1;
    traffic_roads[1].start = {0.0f, 10.0f, 0.0f};
    traffic_roads[1].end = {10.0f, 10.0f, 0.0f};
    {
        std::ofstream traffic(root / "traffic.nft", std::ios::binary);
        traffic.write("NFTR", 4);
        const std::uint32_t version = 1;
        const std::uint32_t count = 2;
        write_binary(traffic, version);
        write_binary(traffic, count);
        traffic.write(reinterpret_cast<const char*>(traffic_roads),
                      sizeof(traffic_roads));
    }
    nfsmw::drive::TrafficRoad traffic_storage[2]{};
    nfsmw::drive::TrafficGraph traffic_graph(traffic_storage, 2);
    assert(traffic_graph.load((root / "traffic.nft").string().c_str()));
    assert(traffic_graph.road_count() == 2);
    assert(traffic_graph.next(0) == traffic_graph.road(1));
    nfsmw::drive::Point3 lane_position{};
    float lane_yaw = 99.0f;
    assert(traffic_graph.sample(0, 0.5f, 1.0f, lane_position, &lane_yaw));
    assert(std::fabs(lane_position.x - 1.0f) < 0.001f &&
           std::fabs(lane_position.y - 5.0f) < 0.001f &&
           std::fabs(lane_yaw) < 0.001f);
    traffic_roads[0].next[0] = 2;
    {
        std::ofstream traffic(root / "traffic_bad.nft", std::ios::binary);
        traffic.write("NFTR", 4);
        const std::uint32_t version = 1;
        const std::uint32_t count = 2;
        write_binary(traffic, version);
        write_binary(traffic, count);
        traffic.write(reinterpret_cast<const char*>(traffic_roads),
                      sizeof(traffic_roads));
    }
    assert(!traffic_graph.load((root / "traffic_bad.nft").string().c_str()));

    assert(traffic_graph.load((root / "traffic.nft").string().c_str()));
    nfsmw::drive::TrafficRoad direction_roads[4]{};
    direction_roads[0].start = {0.0f, 0.0f, 0.0f};
    direction_roads[0].end = {0.0f, 10.0f, 0.0f};
    direction_roads[0].next[0] = 1;
    direction_roads[1].start = {0.0f, 10.0f, 0.0f};
    direction_roads[1].end = {0.0f, 30.0f, 0.0f};
    direction_roads[1].next[0] = 2;
    direction_roads[2].start = {0.0f, 30.0f, 0.0f};
    direction_roads[2].end = {0.0f, 40.0f, 0.0f};
    direction_roads[2].next[0] = 3;
    direction_roads[3].start = {0.0f, 40.0f, 0.0f};
    direction_roads[3].end = {0.0f, 0.0f, 0.0f};
    direction_roads[3].next[0] = 0;
    {
        std::ofstream traffic(root / "traffic_direction.nft", std::ios::binary);
        traffic.write("NFTR", 4);
        write_binary(traffic, static_cast<std::uint32_t>(1));
        write_binary(traffic, static_cast<std::uint32_t>(4));
        traffic.write(reinterpret_cast<const char*>(direction_roads),
                      sizeof(direction_roads));
    }
    nfsmw::drive::TrafficRoad direction_storage[4]{};
    nfsmw::drive::TrafficGraph direction_graph(direction_storage, 4);
    assert(direction_graph.load((root / "traffic_direction.nft").string().c_str()));
    nfsmw::drive::TrafficAgent direction_agent{};
    nfsmw::drive::TrafficSimulation direction_traffic(
        &direction_agent, 1, &direction_graph, {}, {200.0f, 1.7f, 8});
    nfsmw::drive::VehicleState direction_player{};
    direction_player.position = {0.0f, 20.0f, 0.0f};
    direction_player.yaw = 0.0f;
    std::uint32_t direction_seed = 0;
    assert(direction_traffic.spawn_auto(
        direction_player, direction_seed,
        {5.0f, 25.0f, 8.0f, 1.0f, 1.0f, 9.0f, 4}, 0, flat_ground));
    assert(direction_traffic.agent(0) != nullptr);
    assert(direction_traffic.agent(0)->vehicle.position.y >
           direction_player.position.y);
    nfsmw::drive::TrafficAgent auto_agents[1]{};
    nfsmw::drive::TrafficSimulation auto_traffic(
        auto_agents, 1, &traffic_graph, {}, {200.0f, 1.7f, 8});
    nfsmw::drive::VehicleState auto_player{};
    auto_player.position = {0.0f, -10.0f, 0.0f};
    auto_player.yaw = 3.1415926f;
    std::uint32_t auto_seed = 27;
    assert(auto_traffic.spawn_auto(
        auto_player, auto_seed, {5.0f, 20.0f, 8.0f, 1.0f, 1.0f, 9.0f, 2},
        2, flat_ground));
    assert(auto_traffic.active_count() == 1);

    nfsmw::drive::TrafficAgent traffic_agents[2]{};
    nfsmw::drive::TrafficSimulation traffic_simulation(
        traffic_agents, 2, &traffic_graph, {}, {200.0f, 1.7f, 8});
    assert(traffic_simulation.spawn(0, 0.05f, 1.0f, 9.0f, 1));
    assert(traffic_simulation.active_count() == 1);
    nfsmw::drive::VehicleState traffic_player{};
    traffic_player.position = {0.0f, -100.0f, 0.0f};
    for (unsigned frame = 0; frame < 5; ++frame) {
        traffic_simulation.update(traffic_player, 0.1f, flat_ground);
        assert(traffic_simulation.active_count() == 1);
    }
    assert(traffic_simulation.agent(0) != nullptr);
    for (unsigned frame = 0;
         frame < 60 && traffic_simulation.active_count() != 0; ++frame) {
        traffic_simulation.update(traffic_player, 0.1f, flat_ground);
    }
    assert(traffic_simulation.active_count() == 1);
    assert(traffic_simulation.agent(0) != nullptr);
    assert(traffic_simulation.agent(0)->road_index == 1);

    // A vehicle that catches a slower player must expose braking to the
    // renderer so model-specific rear lamps can react without duplicating AI.
    nfsmw::drive::TrafficAgent braking_agents[1]{};
    nfsmw::drive::TrafficSimulation braking_simulation(
        braking_agents, 1, &traffic_graph, {}, {200.0f, 1.7f, 8});
    assert(braking_simulation.spawn(0, 0.1f, 1.0f, 9.0f, 0));
    nfsmw::drive::VehicleState slower_player{};
    slower_player.position = {1.0f, 8.0f, 0.0f};
    braking_simulation.update(slower_player, 0.1f, flat_ground);
    assert(braking_simulation.agent(0) != nullptr);
    assert(braking_simulation.agent(0)->vehicle.braking > 0.5f);

    traffic_simulation.clear();
    assert(traffic_simulation.active_count() == 0);
    std::filesystem::remove_all(root);
}

void test_pursuit_runtime() {
    const std::filesystem::path root = test_work_root() / "pursuit_runtime";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);

    nfsmw::drive::TrafficRoad roads[4]{};
    roads[0].start = {0.0f, -100.0f, 0.0f};
    roads[0].end = {0.0f, -80.0f, 0.0f};
    roads[0].next[0] = 1;
    roads[1].start = {0.0f, -80.0f, 0.0f};
    roads[1].end = {0.0f, -60.0f, 0.0f};
    roads[1].next[0] = 2;
    roads[2].start = {0.0f, -60.0f, 0.0f};
    roads[2].end = {0.0f, -40.0f, 0.0f};
    roads[2].next[0] = 3;
    roads[3].start = {0.0f, -40.0f, 0.0f};
    roads[3].end = {0.0f, -100.0f, 0.0f};
    roads[3].next[0] = 0;
    {
        std::ofstream traffic(root / "traffic.nft", std::ios::binary);
        traffic.write("NFTR", 4);
        write_binary(traffic, static_cast<std::uint32_t>(1));
        write_binary(traffic, static_cast<std::uint32_t>(4));
        traffic.write(reinterpret_cast<const char*>(roads), sizeof(roads));
    }

    nfsmw::drive::TrafficRoad storage[4]{};
    nfsmw::drive::TrafficGraph graph(storage, 4);
    assert(graph.load((root / "traffic.nft").string().c_str()));
    nfsmw::drive::PoliceUnit units[2]{};
    nfsmw::drive::PursuitConfig config{};
    config.spawn_interval = 0.1f;
    config.min_spawn_distance = 45.0f;
    config.max_spawn_distance = 120.0f;
    config.max_candidates = 4;
    config.max_route_hops = 8;
    nfsmw::drive::PursuitRuntime pursuit(units, 2, &graph, {}, config);

    nfsmw::drive::VehicleState player{};
    player.position = {0.0f, 0.0f, 0.0f};
    player.yaw = 0.0f;
    assert(pursuit.start(player, 0x12345678u, 1.0f));
    assert(pursuit.state().status == nfsmw::drive::PursuitStatus::Searching);
    pursuit.raise_heat(10.0f);
    assert(pursuit.state().heat == 5.0f);
    pursuit.update(player, 0.1f, flat_ground);
    assert(pursuit.active_count() == 1u);
    assert(pursuit.state().status == nfsmw::drive::PursuitStatus::Engaged);
    const nfsmw::drive::PoliceUnit* police = pursuit.unit(0);
    assert(police != nullptr && police->active);
    assert(std::isfinite(police->vehicle.position.x) &&
           std::isfinite(police->vehicle.position.y));
    pursuit.update(player, 0.1f, flat_ground);
    assert(pursuit.active_count() >= 1u && pursuit.active_count() <= 2u);
    pursuit.stop();
    assert(pursuit.state().status == nfsmw::drive::PursuitStatus::Inactive);
    assert(pursuit.active_count() == 0u);
    assert(pursuit.unit(0) == nullptr);

    nfsmw::drive::PursuitConfig escape_config = config;
    escape_config.escape_distance = 1.0f;
    escape_config.cooldown_time = 0.15f;
    nfsmw::drive::PursuitRuntime escape_pursuit(
        units, 2, &graph, {}, escape_config);
    assert(escape_pursuit.start(player, 9u, 1.0f));
    escape_pursuit.update(player, 0.1f, flat_ground);
    escape_pursuit.update(player, 0.1f, flat_ground);
    assert(escape_pursuit.state().status ==
           nfsmw::drive::PursuitStatus::Escaped);
    assert(escape_pursuit.active_count() == 0u);

    nfsmw::drive::PursuitConfig bust_config = config;
    bust_config.catch_distance = 200.0f;
    bust_config.escape_distance = 10.0f;
    bust_config.bust_speed = 100.0f;
    bust_config.bust_time = 0.05f;
    nfsmw::drive::PursuitRuntime bust_pursuit(
        units, 2, &graph, {}, bust_config);
    assert(bust_pursuit.start(player, 11u, 1.0f));
    bust_pursuit.update(player, 0.1f, flat_ground);
    bust_pursuit.update(player, 0.1f, flat_ground);
    assert(bust_pursuit.state().status == nfsmw::drive::PursuitStatus::Busted);
    assert(bust_pursuit.active_count() == 0u);

    std::filesystem::remove_all(root);
}

void test_race_opponent_runtime() {
    const std::filesystem::path root = test_work_root() /
        "race_opponent_runtime";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    {
        std::ofstream route(root / "route.nfr", std::ios::binary);
        route.write("NFR1", 4);
        write_binary(route, static_cast<std::uint32_t>(3));
        write_binary(route, static_cast<std::uint32_t>(5));
        write_binary(route, static_cast<std::uint32_t>(1));
        const float parameters[4] = {0.0f, 0.0f, 0.0f, 40.0f};
        route.write(reinterpret_cast<const char*>(parameters),
                    sizeof(parameters));
        const float lateral = 2.0f;
        write_binary(route, lateral);
        const nfsmw::drive::Point3 points[5] = {
            {0.0f, 0.0f, 0.0f}, {0.0f, 40.0f, 0.0f},
            {40.0f, 40.0f, 0.0f}, {40.0f, 0.0f, 0.0f},
            {0.0f, 0.0f, 0.0f}};
        route.write(reinterpret_cast<const char*>(points), sizeof(points));
        const float gate[6] = {40.0f, 40.0f, 0.0f, 12.0f, 80.0f, 15.0f};
        route.write(reinterpret_cast<const char*>(gate), sizeof(gate));
    }
    nfsmw::drive::Point3 points[5]{};
    float lengths[5]{};
    nfsmw::drive::RaceGate gates[1]{};
    nfsmw::drive::RaceRoute route(
        points, 5, lengths, 5, gates, 1);
    assert(route.load((root / "route.nfr").string().c_str()));

    nfsmw::drive::RaceOpponentConfig config{};
    config.max_speed = 30.0f;
    config.min_speed = 5.0f;
    config.lookahead = 6.0f;
    nfsmw::drive::RaceOpponentRuntime opponent({}, config);
    assert(opponent.start(route));
    assert(opponent.active());
    nfsmw::drive::VehicleState player{};
    player.position = {0.0f, 0.0f, 0.0f};
    for (unsigned frame = 0; frame < 20; ++frame) {
        opponent.update(player, 0.0f, 0.1f, flat_ground);
    }
    assert(opponent.state().status ==
               nfsmw::drive::RaceOpponentStatus::Running ||
           opponent.state().status ==
               nfsmw::drive::RaceOpponentStatus::Finished);
    assert(opponent.state().route_distance > 40.0f);
    assert(std::isfinite(opponent.state().vehicle.position.x) &&
           std::isfinite(opponent.state().vehicle.position.y));

    nfsmw::drive::RaceOpponentConfig lapped_config = config;
    lapped_config.laps = 2u;
    nfsmw::drive::RaceOpponentRuntime lapped({}, lapped_config);
    assert(lapped.start(route));
    for (unsigned frame = 0; frame < 150; ++frame) {
        lapped.update(player, 0.0f, 0.1f, flat_ground);
    }
    assert(lapped.state().lap >= 1u ||
           lapped.state().status == nfsmw::drive::RaceOpponentStatus::Finished);

    nfsmw::drive::VehicleTuning stalled_tuning{};
    stalled_tuning.engine_acceleration = 0.0f;
    nfsmw::drive::RaceOpponentConfig recovery_config = config;
    recovery_config.stuck_threshold = 0.25f;
    nfsmw::drive::RaceOpponentRuntime recovering(
        stalled_tuning, recovery_config);
    assert(recovering.start(route));
    for (unsigned frame = 0; frame < 8; ++frame) {
        recovering.update(player, 0.0f, 0.1f, flat_ground);
    }
    assert(recovering.state().recoveries > 0u);
    assert(recovering.active());
    recovering.stop();
    assert(!recovering.active());

    nfsmw::drive::EventDescriptor event{};
    event.profile_valid = true;
    event.opponent_preset_count = 2u;
    std::strncpy(event.opponent_presets[0], "RAZORMUSTANG",
                 sizeof(event.opponent_presets[0]) - 1u);
    std::strncpy(event.opponent_presets[1], "MUSTANGGT",
                 sizeof(event.opponent_presets[1]) - 1u);
    nfsmw::drive::RaceOpponentGridRuntime grid;
    assert(grid.start(route, &event));
    assert(grid.count() == 2u && grid.active_count() == 2u);
    assert(std::strcmp(grid.preset(0), "RAZORMUSTANG") == 0);
    assert(std::strcmp(grid.preset(1), "MUSTANGGT") == 0);
    for (unsigned frame = 0; frame < 5; ++frame) {
        grid.update(player, 0.0f, 0.1f, flat_ground);
    }
    assert(grid.opponent(1) != nullptr && grid.opponent(1)->active());
    grid.stop();
    assert(grid.count() == 0u && grid.active_count() == 0u);
    std::filesystem::remove_all(root);
}

void test_traffic_vehicle_pack() {
    const std::filesystem::path root = test_work_root() / "traffic_vehicle";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    nfsmw::drive::TrafficVehicleTriangle source{};
    source.position[0] = 1.0f;
    source.position[4] = 1.0f;
    source.position[8] = 1.0f;
    source.uv[0] = 0.25f;
    source.uv[3] = 0.5f;
    source.uv[5] = 0.75f;
    source.color = 0xff102030u;
    {
        std::ofstream mesh(root / "car.nfc", std::ios::binary);
        mesh.write("NFCT", 4);
        write_binary(mesh, static_cast<std::uint32_t>(1));
        write_binary(mesh, static_cast<std::uint32_t>(1));
        mesh.write(reinterpret_cast<const char*>(&source), sizeof(source));
    }
    {
        std::ofstream metadata(root / "car.nfa", std::ios::binary);
        metadata.write("NFAW", 4);
        write_binary(metadata, static_cast<std::uint32_t>(1));
        write_binary(metadata, static_cast<std::uint32_t>(1));
        float values[15]{};
        values[0] = 0.72f;
        values[1] = 1.35f;
        values[2] = 0.36f;
        values[12] = 0.3022f;
        metadata.write(reinterpret_cast<const char*>(values), sizeof(values));
        const std::uint8_t part = 2;
        metadata.write(reinterpret_cast<const char*>(&part), sizeof(part));
    }
    std::vector<std::uint32_t> atlas(512u * 512u, 0xff405060u);
    {
        std::ofstream texture(root / "car.rgba", std::ios::binary);
        texture.write(reinterpret_cast<const char*>(atlas.data()),
                      static_cast<std::streamsize>(atlas.size() *
                                                   sizeof(std::uint32_t)));
    }
    nfsmw::drive::TrafficVehicleTriangle storage[2]{};
    std::uint8_t part_storage[2]{};
    std::vector<std::uint32_t> pixels(512u * 512u);
    nfsmw::drive::TrafficVehiclePack pack(
        storage, 2, pixels.data(), pixels.size(), part_storage, 2);
    assert(pack.load(root.string().c_str()));
    assert(pack.loaded() && pack.triangle_count() == 1);
    assert(pack.triangles()[0].color == source.color);
    assert(pack.atlas_width() == 512u && pack.atlas_height() == 512u);
    assert(std::fabs(pack.metadata().wheel_pivots[0] - 0.72f) < 0.0001f);
    assert(std::fabs(pack.metadata().wheel_radius - 0.3022f) < 0.0001f);
    assert(pack.part(0) == 2u);

    {
        std::ofstream invalid(root / "car.nfc", std::ios::binary);
        invalid.write("NFCT", 4);
        write_binary(invalid, static_cast<std::uint32_t>(1));
        write_binary(invalid, static_cast<std::uint32_t>(3));
    }
    pack.clear();
    assert(!pack.load(root.string().c_str()));
    {
        nfsmw::drive::TrafficVehicleTriangle invalid = source;
        invalid.position[0] = 1000000.0f;
        std::ofstream mesh(root / "car.nfc", std::ios::binary);
        mesh.write("NFCT", 4);
        write_binary(mesh, static_cast<std::uint32_t>(1));
        write_binary(mesh, static_cast<std::uint32_t>(1));
        mesh.write(reinterpret_cast<const char*>(&invalid), sizeof(invalid));
    }
    assert(!pack.load(root.string().c_str()));

    const char* police_path = std::getenv("NFSMW_POLICE_MODEL_ROOT");
    if (police_path != nullptr && police_path[0] != '\0') {
        static nfsmw::drive::TrafficVehicleTriangle police_triangles[6000];
        static std::uint8_t police_parts[6000];
        static std::vector<std::uint32_t> police_pixels(512u * 512u);
        nfsmw::drive::TrafficVehiclePack police_pack(
            police_triangles, 6000, police_pixels.data(),
            police_pixels.size(), police_parts, 6000);
        assert(police_pack.load(police_path));
        assert(police_pack.triangle_count() > 0u &&
               police_pack.triangle_count() <= 6000u);
        assert(police_pack.metadata().wheel_radius > 0.1f &&
               police_pack.metadata().wheel_radius < 1.0f);
        bool has_light_geometry = false;
        for (std::size_t index = 0; index < police_pack.triangle_count();
             ++index) {
            has_light_geometry = has_light_geometry ||
                police_pack.part(index) == 5u;
        }
        assert(has_light_geometry);
    }
    std::filesystem::remove_all(root);
}

void write_event_record(std::ofstream& output, const char* id,
                        const char* opponent, const char* route,
                        std::uint8_t kind, std::uint16_t next,
                        std::uint32_t unlock_mask) {
    char id_field[16]{};
    char opponent_field[24]{};
    char route_field[64]{};
    std::strncpy(id_field, id, sizeof(id_field) - 1u);
    std::strncpy(opponent_field, opponent, sizeof(opponent_field) - 1u);
    std::strncpy(route_field, route, sizeof(route_field) - 1u);
    output.write(id_field, sizeof(id_field));
    output.write(opponent_field, sizeof(opponent_field));
    output.write(route_field, sizeof(route_field));
    const std::uint8_t laps = 1;
    const std::uint8_t flags = 1;
    const std::uint8_t reserved = 0;
    const std::uint16_t reserved_word = 0;
    const float target_seconds = 120.0f;
    write_binary(output, kind);
    write_binary(output, laps);
    write_binary(output, flags);
    write_binary(output, reserved);
    write_binary(output, next);
    write_binary(output, reserved_word);
    write_binary(output, unlock_mask);
    write_binary(output, target_seconds);
}

void test_event_catalog_and_career() {
    const std::filesystem::path root = test_work_root() / "events";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const std::filesystem::path path = root / "events.nfe";
    {
        std::ofstream output(path, std::ios::binary);
        output.write("NFE1", 4);
        write_binary(output, static_cast<std::uint32_t>(1));
        write_binary(output, static_cast<std::uint32_t>(3));
        write_event_record(output, "16.1.0", "RAZOR", "first.nfr", 0, 1, 0);
        write_event_record(output, "16.2.2", "RONNIE", "first.nfr", 1, 2, 1u << 0);
        write_event_record(output, "16.2.3", "BULL", "first.nfr", 2,
                           0xffffu, 1u << 1);
    }
    {
        std::ofstream output(root / "events.nfp", std::ios::binary);
        output.write("NFP1", 4);
        write_binary(output, static_cast<std::uint32_t>(1));
        write_binary(output, static_cast<std::uint32_t>(1));
        char id[16]{};
        char preset[24]{};
        std::strncpy(id, "16.1.0", sizeof(id) - 1u);
        std::strncpy(preset, "RAZORMUSTANG", sizeof(preset) - 1u);
        output.write(id, sizeof(id));
        output.write(preset, sizeof(preset));
        write_binary(output, static_cast<std::int32_t>(75));
        write_binary(output, static_cast<std::int32_t>(20));
        write_binary(output, 0.0f);
        write_binary(output, 0.005f);
        write_binary(output, 0.0f);
        write_binary(output, 0.0f);
        write_binary(output, 60.0f);
        write_binary(output, static_cast<std::uint32_t>(2));
    }
    nfsmw::drive::EventDescriptor descriptors[4]{};
    nfsmw::drive::EventCatalog catalog(descriptors, 4);
    assert(catalog.load(path.string().c_str()));
    assert(catalog.count() == 3);
    assert(catalog.find("16.2.2") != nullptr);
    assert(catalog.find("bad") == nullptr);
    const nfsmw::drive::EventDescriptor* profiled = catalog.find("16.1.0");
    assert(profiled != nullptr && profiled->profile_valid);
    assert(std::strcmp(profiled->opponent_preset, "RAZORMUSTANG") == 0);
    assert(profiled->opponent_preset_count == 1u);
    assert(std::strcmp(profiled->opponent_presets[0], "RAZORMUSTANG") == 0);
    assert(profiled->difficulty_level == 75 &&
           profiled->opponent_skill_level == 20);
    assert(std::fabs(profiled->catchup_derivative - 0.005f) < 0.0001f);
    const nfsmw::drive::RaceOpponentConfig profile_config =
        nfsmw::drive::opponent_config_for_event(profiled);
    assert(profile_config.max_speed > 36.0f &&
           profile_config.steering_gain > 2.2f &&
           profile_config.source_catchup_derivative > 0.0f);

    nfsmw::drive::CareerRuntime career;
    assert(career.start(catalog));
    assert(career.state().status == nfsmw::drive::CareerStatus::Ready);
    assert(career.current_event() != nullptr);
    assert(std::strcmp(career.current_event()->opponent, "RAZOR") == 0);
    assert(career.begin_event());
    assert(career.complete_event(false));
    assert(career.state().current_event == 0u);
    assert(career.state().attempts == 1u && career.state().wins == 0u);
    assert(career.begin_event());
    assert(career.complete_event(true));
    assert(career.state().current_event == 1u);
    assert(!career.unlocked(2));
    assert(career.begin_event());
    assert(career.complete_event(true));
    assert(career.state().current_event == 2u);
    assert(career.begin_event());
    assert(career.complete_event(true));
    assert(career.state().status == nfsmw::drive::CareerStatus::Complete);
    assert(career.current_event() == nullptr);
    assert(career.state().wins == 3u && career.state().attempts == 4u);

    nfsmw::drive::CareerState saved_state = career.state();
    nfsmw::drive::CareerRuntime restored;
    assert(restored.restore(catalog, saved_state));
    assert(restored.state().status == nfsmw::drive::CareerStatus::Complete);
    assert(restored.state().wins == 3u && restored.state().attempts == 4u);

    // NFP1 v2 carries the bounded opponent list while the catalog reader
    // keeps accepting the v1 record written above.
    {
        std::ofstream output(root / "events.nfp", std::ios::binary |
                             std::ios::trunc);
        output.write("NFP1", 4);
        write_binary(output, static_cast<std::uint32_t>(2));
        write_binary(output, static_cast<std::uint32_t>(1));
        char id[16]{};
        char preset[24]{};
        std::strncpy(id, "16.1.0", sizeof(id) - 1u);
        std::strncpy(preset, "RAZORMUSTANG", sizeof(preset) - 1u);
        output.write(id, sizeof(id));
        write_binary(output, static_cast<std::uint32_t>(2));
        output.write(preset, sizeof(preset));
        std::memset(preset, 0, sizeof(preset));
        std::strncpy(preset, "MUSTANGGT", sizeof(preset) - 1u);
        output.write(preset, sizeof(preset));
        std::memset(preset, 0, sizeof(preset));
        for (unsigned index = 2; index <
             nfsmw::drive::kOpponentPresetCapacity; ++index) {
            output.write(preset, sizeof(preset));
        }
        write_binary(output, static_cast<std::int32_t>(75));
        write_binary(output, static_cast<std::int32_t>(20));
        write_binary(output, 0.0f);
        write_binary(output, 0.005f);
        write_binary(output, 0.0f);
        write_binary(output, 0.0f);
        write_binary(output, 60.0f);
        write_binary(output, static_cast<std::uint32_t>(2));
    }
    nfsmw::drive::EventDescriptor v2_descriptors[4]{};
    nfsmw::drive::EventCatalog v2_catalog(v2_descriptors, 4);
    assert(v2_catalog.load(path.string().c_str()));
    const nfsmw::drive::EventDescriptor* v2_profile =
        v2_catalog.find("16.1.0");
    assert(v2_profile != nullptr && v2_profile->profile_valid);
    assert(v2_profile->opponent_preset_count == 2u);
    assert(std::strcmp(v2_profile->opponent_presets[1], "MUSTANGGT") == 0);
    assert(v2_profile->opponent_profile_count == 2u);

    // NFP1 v3 preserves each authored opponent's source tuning instead of
    // forcing every grid slot to use the primary rival's values.
    {
        std::ofstream output(root / "events.nfp", std::ios::binary |
                             std::ios::trunc);
        output.write("NFP1", 4);
        write_binary(output, static_cast<std::uint32_t>(3));
        write_binary(output, static_cast<std::uint32_t>(1));
        char id[16]{};
        std::strncpy(id, "16.1.0", sizeof(id) - 1u);
        output.write(id, sizeof(id));
        write_binary(output, static_cast<std::uint32_t>(2));
        char profile_preset[24]{};
        std::strncpy(profile_preset, "RAZORMUSTANG",
                     sizeof(profile_preset) - 1u);
        output.write(profile_preset, sizeof(profile_preset));
        write_binary(output, static_cast<std::int32_t>(20));
        write_binary(output, 0.25f);
        write_binary(output, 0.005f);
        write_binary(output, 0.10f);
        std::memset(profile_preset, 0, sizeof(profile_preset));
        std::strncpy(profile_preset, "MUSTANGGT",
                     sizeof(profile_preset) - 1u);
        output.write(profile_preset, sizeof(profile_preset));
        write_binary(output, static_cast<std::int32_t>(80));
        write_binary(output, 0.75f);
        write_binary(output, 0.012f);
        write_binary(output, 0.30f);
        std::memset(profile_preset, 0, sizeof(profile_preset));
        for (unsigned index = 2; index <
             nfsmw::drive::kOpponentPresetCapacity; ++index) {
            output.write(profile_preset, sizeof(profile_preset));
            write_binary(output, static_cast<std::int32_t>(-1));
            write_binary(output, 0.0f);
            write_binary(output, 0.0f);
            write_binary(output, 0.0f);
        }
        write_binary(output, static_cast<std::int32_t>(75));
        write_binary(output, static_cast<std::int32_t>(20));
        write_binary(output, 0.0f);
        write_binary(output, 0.005f);
        write_binary(output, 0.0f);
        write_binary(output, 0.0f);
        write_binary(output, 60.0f);
        write_binary(output, static_cast<std::uint32_t>(2));
    }
    nfsmw::drive::EventDescriptor v3_descriptors[4]{};
    nfsmw::drive::EventCatalog v3_catalog(v3_descriptors, 4);
    assert(v3_catalog.load(path.string().c_str()));
    const nfsmw::drive::EventDescriptor* v3_profile =
        v3_catalog.find("16.1.0");
    assert(v3_profile != nullptr && v3_profile->profile_valid);
    assert(v3_profile->opponent_profile_count == 2u);
    assert(std::strcmp(v3_profile->opponent_profiles[1].preset,
                       "MUSTANGGT") == 0);
    assert(v3_profile->opponent_profiles[1].skill_level == 80);
    assert(std::fabs(v3_profile->opponent_profiles[1].min_ai_performance -
                     0.75f) < 0.0001f);
    const nfsmw::drive::RaceOpponentConfig source_config =
        nfsmw::drive::opponent_config_for_profile(v3_profile, 1u);
    assert(source_config.steering_gain >
           nfsmw::drive::opponent_config_for_profile(v3_profile, 0u)
               .steering_gain);
    assert(source_config.source_catchup_integral > 0.2f);

    const char* external_path = std::getenv("NFSMW_EVENT_CATALOG_PATH");
    if (external_path != nullptr && external_path[0] != '\0') {
        nfsmw::drive::EventDescriptor external_descriptors[16]{};
        nfsmw::drive::EventCatalog external_catalog(
            external_descriptors, 16);
        assert(external_catalog.load(external_path));
        assert(external_catalog.count() == 6u);
        assert(external_catalog.find("16.2.1") != nullptr);
        const nfsmw::drive::EventDescriptor* multi_event =
            external_catalog.find("16.1.1");
        assert(multi_event != nullptr &&
               multi_event->opponent_profile_count >= 3u);
        assert(multi_event->laps == 2u);
        assert(std::strcmp(multi_event->opponent_profiles[0].preset,
                           "OPM_MUSTANG_BOSS") == 0);
    }
    const char* external_route_path = std::getenv("NFSMW_EVENT_ROUTE_PATH");
    if (external_route_path != nullptr && external_route_path[0] != '\0') {
        nfsmw::drive::Point3 points[4096]{};
        float lengths[4096]{};
        nfsmw::drive::RaceGate gates[32]{};
        nfsmw::drive::RaceRoute route(
            points, 4096, lengths, 4096, gates, 32);
        assert(route.load(external_route_path));
        assert(route.total_length() >= 100.0f && route.gate_count() > 0u);
    }

    std::filesystem::remove_all(root);
}

void test_event_barrier_catalog() {
    const std::filesystem::path root = test_work_root() / "event-barriers";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const std::filesystem::path path = root / "events.nfb";
    {
        std::ofstream output(path, std::ios::binary);
        output.write("NFB1", 4);
        write_binary(output, static_cast<std::uint32_t>(1));
        write_binary(output, static_cast<std::uint32_t>(1));
        char id[16]{};
        std::strncpy(id, "16.2.3", sizeof(id) - 1u);
        output.write(id, sizeof(id));
        const std::uint8_t count = 2;
        const std::uint8_t reserved[3]{};
        output.write(reinterpret_cast<const char*>(&count), sizeof(count));
        output.write(reinterpret_cast<const char*>(reserved), sizeof(reserved));
        write_binary(output, static_cast<std::uint32_t>(223));
        write_binary(output, static_cast<std::uint32_t>(719));
        for (std::size_t i = 2; i < nfsmw::drive::kEventBarrierCapacity; ++i) {
            write_binary(output, static_cast<std::uint32_t>(0));
        }
        output.put(static_cast<char>(1));
        output.put(static_cast<char>(0));
        for (std::size_t i = 2; i < nfsmw::drive::kEventBarrierCapacity; ++i) {
            output.put(static_cast<char>(0));
        }
    }
    nfsmw::drive::EventBarrierDescriptor descriptors[2]{};
    nfsmw::drive::EventBarrierCatalog catalog(descriptors, 2);
    assert(catalog.load(path.string().c_str()));
    assert(catalog.count() == 1u);
    const auto* event = catalog.find("16.2.3");
    assert(event != nullptr && event->count == 2u);
    assert(event->spline_ids[0] == 223u && event->spline_ids[1] == 719u);
    assert(event->active[0] == 1u && event->active[1] == 0u);
    assert(catalog.find("missing") == nullptr);

    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write("NFB1", 4);
        write_binary(output, static_cast<std::uint32_t>(2));
        write_binary(output, static_cast<std::uint32_t>(1));
        char id[16]{};
        std::strncpy(id, "16.2.3", sizeof(id) - 1u);
        const std::uint8_t count = 2u;
        const std::uint8_t reserved[3]{};
        output.write(id, sizeof(id));
        output.write(reinterpret_cast<const char*>(&count), sizeof(count));
        output.write(reinterpret_cast<const char*>(reserved), sizeof(reserved));
        write_binary(output, static_cast<std::uint32_t>(223));
        write_binary(output, static_cast<std::uint32_t>(719));
        for (std::size_t i = 2; i < nfsmw::drive::kEventBarrierCapacity; ++i) {
            write_binary(output, static_cast<std::uint32_t>(0));
        }
        output.put(static_cast<char>(1));
        output.put(static_cast<char>(0));
        for (std::size_t i = 2; i < nfsmw::drive::kEventBarrierCapacity; ++i) {
            output.put(static_cast<char>(0));
        }
        write_binary(output, 0.25f);
        for (std::size_t i = 1; i < nfsmw::drive::kEventBarrierCapacity; ++i) {
            write_binary(output, 0.0f);
        }
        output.put(static_cast<char>(1));
        output.put(static_cast<char>(0));
        for (std::size_t i = 2; i < nfsmw::drive::kEventBarrierCapacity; ++i) {
            output.put(static_cast<char>(0));
        }
    }
    assert(catalog.load(path.string().c_str()));
    event = catalog.find("16.2.3");
    assert(event != nullptr && event->mapped[0] == 1u &&
           std::fabs(event->route_fraction[0] - 0.25f) < 0.0001f);
    std::filesystem::remove_all(root);
}

void test_career_store() {
    const std::filesystem::path root = test_work_root() / "career-store";
    std::filesystem::remove_all(root);
    nfsmw::drive::CareerStore store;
    nfsmw::drive::CareerSaveRecord loaded{};
    assert(store.load(root.string().c_str(), loaded) ==
           nfsmw::drive::CareerStoreStatus::Missing);
    nfsmw::drive::CareerSaveRecord saved{};
    std::strncpy(saved.alias, "JAIRO", sizeof(saved.alias) - 1u);
    saved.completed_mask = 3u;
    saved.current_event = 2u;
    saved.wins = 2u;
    saved.attempts = 3u;
    saved.status = 1u;
    saved.best_time_ms[0] = 125000u;
    assert(store.save(root.string().c_str(), saved));
    saved.completed_mask = 7u;
    saved.current_event = 3u;
    saved.wins = 3u;
    saved.attempts = 4u;
    assert(store.save(root.string().c_str(), saved));
    assert(store.load(root.string().c_str(), loaded) ==
           nfsmw::drive::CareerStoreStatus::Loaded);
    assert(loaded.sequence == 2u && loaded.completed_mask == 7u &&
           loaded.current_event == 3u &&
           std::strcmp(loaded.alias, "JAIRO") == 0 &&
           loaded.best_time_ms[0] == 125000u);

    nfsmw::drive::CareerSaveRecord timed{};
    assert(store.record_time(root.string().c_str(), 0u, 130000u, timed));
    assert(timed.best_time_ms[0] == 125000u);
    assert(store.record_time(root.string().c_str(), 0u, 110000u, timed));
    assert(timed.best_time_ms[0] == 110000u);
    assert(!store.record_time(root.string().c_str(), 5u, 100000u, timed));

    {
        std::fstream corrupt(root / "career-0.nfs",
                             std::ios::in | std::ios::out | std::ios::binary);
        assert(corrupt.is_open());
        corrupt.seekp(40);
        const char byte = '\x7f';
        corrupt.write(&byte, 1);
    }
    assert(store.load(root.string().c_str(), loaded) ==
           nfsmw::drive::CareerStoreStatus::Loaded);
    assert(loaded.sequence == 2u && loaded.completed_mask == 7u &&
           loaded.best_time_ms[0] == 125000u);
    saved.completed_mask = 15u;
    assert(!store.save(root.string().c_str(), saved));
    assert(store.load(root.string().c_str(), loaded) ==
           nfsmw::drive::CareerStoreStatus::Loaded);
    assert(loaded.sequence == 2u && loaded.completed_mask == 7u &&
           loaded.best_time_ms[0] == 125000u);
    std::filesystem::remove_all(root);
}

} // namespace

int main() {
    test_render_queue();
    test_world_projection();
    test_world_map();
    test_texture_cache();
    test_tile_stream();
    test_world_renderer();
    test_tile_pack_reader();
    test_vehicle_simulation();
    test_vehicle_contact();
    test_race_route();
    test_pursuit_runtime();
    test_race_opponent_runtime();
    test_traffic_vehicle_pack();
    test_event_catalog_and_career();
    test_event_barrier_catalog();
    test_career_store();

    nfsmw::render::TriangleBudget budget(4);
    assert(budget.take_indices(15) == 4);
    assert(budget.remaining() == 0);
    assert(budget.take_indices(300) == 0);

    constexpr unsigned width = 32;
    constexpr unsigned height = 24;
    std::vector<std::uint32_t> pixels(width * height, 0);
    std::vector<float> depth(width * height, -1000.0f);

    const nfsmw::render::RasterTarget target{
        pixels.data(), depth.data(), width, height, width};
    const nfsmw::render::ScreenVertex triangle[3] = {
        {4.0f, 4.0f, 2.0f}, {27.0f, 5.0f, 2.0f}, {8.0f, 20.0f, 2.0f}};

    assert(nfsmw::render::rasterize_triangle(target, triangle, 0xff3366ccu));
    const auto filled = std::count_if(
        pixels.begin(), pixels.end(), [](std::uint32_t pixel) { return pixel != 0; });
    assert(filled > 0);

    const std::uint32_t before = pixels[8 * width + 10];
    const nfsmw::render::ScreenVertex farther[3] = {
        {4.0f, 4.0f, 1.0f}, {27.0f, 5.0f, 1.0f}, {8.0f, 20.0f, 1.0f}};
    nfsmw::render::rasterize_triangle(target, farther, 0xffff0000u);
    assert(pixels[8 * width + 10] == before);

    const nfsmw::render::ScreenVertex offscreen[3] = {
        {-30.0f, -30.0f, 1.0f}, {-20.0f, -30.0f, 1.0f},
        {-25.0f, -20.0f, 1.0f}};
    assert(!nfsmw::render::rasterize_triangle(target, offscreen, 0xffffffffu));

    const nfsmw::render::ScreenVertex invalid[3] = {
        {4.0f, 4.0f, 2.0f}, {27.0f, 5.0f, 2.0f},
        {8.0f, 20.0f, std::nanf("")}};
    assert(!nfsmw::render::rasterize_triangle(target, invalid, 0xffffffffu));
    return 0;
}
