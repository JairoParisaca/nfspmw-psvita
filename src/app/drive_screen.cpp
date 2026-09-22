#include "nfsmw/app/drive_screen.hpp"

#include "nfsmw/assets/resources.hpp"
#include "nfsmw/platform/file.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace nfsmw::app {
namespace {

constexpr unsigned kTileSlots = 25;
constexpr unsigned kRenderQueueCapacity = 24000;
constexpr unsigned kTextureEntries = 256;
constexpr std::size_t kTextureBytes = 16u * 1024u * 1024u;
constexpr unsigned kScreenWidth = 960;
constexpr unsigned kScreenHeight = 544;

// These pools are deliberately static. A Quick Race can therefore be opened
// from the frontend without placing megabytes of renderer state on the Vita
// thread stack. They are also the exact boundary that can be moved to a
// dedicated high-memory pool once the GXM backend is enabled.
alignas(64) world::TileSlot tile_slots[kTileSlots];
alignas(64) render::RenderPrimitive render_queue[kRenderQueueCapacity];
alignas(64) render::TextureCacheEntry texture_entries[kTextureEntries];
alignas(64) float depth_buffer[kScreenWidth * kScreenHeight];

alignas(64) world::WorldScene world_scene(
    tile_slots, kTileSlots, render_queue, kRenderQueueCapacity,
    texture_entries, kTextureEntries, kTextureBytes,
    [] {
        world::WorldRuntimeConfig config{};
        config.stream.radius = 2;
        config.stream.max_loads_per_update = 2;
        config.stream.byte_capacity = 96u * 1024u * 1024u;
        config.render.max_triangles = kRenderQueueCapacity;
        return config;
    }());

alignas(16) drive::DriveScene drive_scene(&world_scene);

bool path_directory(const char* file_path, char* directory,
                    std::size_t capacity) {
    if (file_path == nullptr || directory == nullptr || capacity == 0) {
        return false;
    }
    const std::size_t length = std::strlen(file_path);
    if (length == 0 || length + 1 > capacity) {
        return false;
    }
    std::memcpy(directory, file_path, length + 1);
    char* slash = std::strrchr(directory, '/');
    char* backslash = std::strrchr(directory, '\\');
    if (backslash != nullptr && (slash == nullptr || backslash > slash)) {
        slash = backslash;
    }
    if (slash == nullptr || slash == directory) {
        return false;
    }
    *slash = '\0';
    return true;
}

float triangle_center(const world::TilePackTriangle& triangle,
                      unsigned axis) {
    return (triangle.position[axis] + triangle.position[axis + 3u] +
            triangle.position[axis + 6u]) / 3.0f;
}

} // namespace

DriveScreen::DriveScreen(std::uint32_t* pixels, unsigned width,
                         unsigned height, unsigned pitch)
    : pixels_(pixels), width_(width), height_(height), pitch_(pitch) {}

DriveScreen::~DriveScreen() { close(); }

bool DriveScreen::resolve_world_roots() {
    char world_index[256]{};
    if (!assets::resolve_data_path("WORLD/world.nfi", world_index,
                                  sizeof(world_index)) ||
        !path_directory(world_index, world_root_, sizeof(world_root_))) {
        platform::log("[nfsmw-drive] WORLD/world.nfi not found\n");
        return false;
    }

    texture_root_[0] = '\0';
    char texture_index[256]{};
    if (assets::resolve_data_path("WORLD/TEXTURES/textures.nfi",
                                  texture_index, sizeof(texture_index)) &&
        path_directory(texture_index, texture_root_, sizeof(texture_root_))) {
        platform::log("[nfsmw-drive] texture atlas: %s\n", texture_root_);
    } else {
        platform::log("[nfsmw-drive] texture atlas absent; using material colors\n");
    }
    return true;
}

bool DriveScreen::choose_spawn(world::TileCoord center,
                               drive::VehicleState& initial) const {
    const world::WorldRuntime& runtime = world_scene.runtime();
    for (std::size_t i = 0; i < runtime.stream().slot_capacity(); ++i) {
        const world::TileSlot* slot = runtime.stream().slot(i);
        if (slot == nullptr || !slot->loaded || slot->payload == nullptr) {
            continue;
        }
        const auto* tile = static_cast<const world::TilePackTile*>(
            slot->payload);
        if (tile->info.road_count != 0) {
            const world::TilePackTriangle& road = tile->road[0];
            initial.position.x = triangle_center(road, 0);
            initial.position.y = triangle_center(road, 1);
            initial.position.z = triangle_center(road, 2) + 0.25f;
            float best_length = 0.0f;
            float best_dx = 0.0f;
            float best_dy = 1.0f;
            for (unsigned edge = 0; edge < 3; ++edge) {
                const unsigned next = (edge + 1u) % 3u;
                const float dx = road.position[next * 3u] -
                    road.position[edge * 3u];
                const float dy = road.position[next * 3u + 1u] -
                    road.position[edge * 3u + 1u];
                const float length = dx * dx + dy * dy;
                if (std::isfinite(length) && length > best_length) {
                    best_length = length;
                    best_dx = dx;
                    best_dy = dy;
                }
            }
            // Vehicle forward is (sin(yaw), cos(yaw)); align it with the
            // longest edge so the first fixed step stays on the road patch.
            initial.yaw = std::atan2(best_dx, best_dy);
            initial.speed = 0.0f;
            return true;
        }
    }
    const world::TilePackIndexEntry* entry =
        runtime.reader().find(center);
    if (entry == nullptr) {
        return false;
    }
    initial.position.x = static_cast<float>(center.x * 128 + 64);
    initial.position.y = static_cast<float>(center.y * 128 + 64);
    initial.position.z = 0.0f;
    return true;
}

world::TileCoord DriveScreen::current_tile() const {
    const drive::VehicleState* state = player();
    if (state == nullptr) {
        return {};
    }
    return {static_cast<int>(std::floor(state->position.x / 128.0f)),
            static_cast<int>(std::floor(state->position.y / 128.0f))};
}

bool DriveScreen::open() {
    close();
    if (pixels_ == nullptr || width_ == 0 || height_ == 0 ||
        pitch_ < width_ || width_ > kScreenWidth || height_ > kScreenHeight ||
        !resolve_world_roots()) {
        return false;
    }
    // open_at() resets the previous scene, so copy the resolved strings
    // before handing them over instead of passing our member buffers through
    // that reset.
    char resolved_world[sizeof(world_root_)]{};
    char resolved_texture[sizeof(texture_root_)]{};
    std::memcpy(resolved_world, world_root_, sizeof(resolved_world));
    std::memcpy(resolved_texture, texture_root_, sizeof(resolved_texture));
    return open_at(resolved_world, resolved_texture[0] != '\0'
        ? resolved_texture : nullptr);
}

bool DriveScreen::open_at(const char* world_root, const char* texture_root) {
    close();
    if (pixels_ == nullptr || width_ == 0 || height_ == 0 ||
        pitch_ < width_ || width_ > kScreenWidth || height_ > kScreenHeight ||
        world_root == nullptr || world_root[0] == '\0') {
        return false;
    }
    const int world_length = std::snprintf(
        world_root_, sizeof(world_root_), "%s", world_root);
    const int texture_length = texture_root == nullptr ? 0 : std::snprintf(
        texture_root_, sizeof(texture_root_), "%s", texture_root);
    if (world_length <= 0 || static_cast<std::size_t>(world_length) >=
            sizeof(world_root_) || texture_length < 0 ||
        static_cast<std::size_t>(texture_length) >= sizeof(texture_root_)) {
        close();
        return false;
    }
    if (!world_scene.open(world_root_, texture_root)) {
        platform::log("[nfsmw-drive] world pack could not be opened: %s\n",
                      world_root_);
        return false;
    }
    const world::TilePackReader& reader = world_scene.runtime().reader();
    const world::TilePackIndexEntry* first = reader.entry(0);
    if (first == nullptr) {
        world_scene.close();
        return false;
    }
    // The index is sorted by coordinate, while the first coordinate can be a
    // scenery-only edge tile. Start at the first tile that advertises road
    // triangles so the initial vehicle has a valid ground surface.
    const world::TilePackIndexEntry* spawn_entry = first;
    for (std::size_t i = 0; i < reader.header().tile_count; ++i) {
        const world::TilePackIndexEntry* candidate = reader.entry(i);
        if (candidate != nullptr && candidate->road_count != 0u) {
            spawn_entry = candidate;
            break;
        }
    }
    const world::TileCoord center{spawn_entry->x, spawn_entry->y};
    const world::TileUpdateResult streamed = world_scene.update(center, true);
    if (!streamed.success) {
        platform::log("[nfsmw-drive] initial stream failed at tile %d,%d\n",
                      center.x, center.y);
        world_scene.close();
        return false;
    }
    drive::VehicleState initial{};
    if (!choose_spawn(center, initial) || !drive_scene.start_free_roam(center, initial)) {
        world_scene.close();
        return false;
    }
    float spawn_ground = 0.0f;
    const bool spawn_grounded = world_scene.ground(
        initial.position.x, initial.position.y, initial.position.z,
        &spawn_ground);
    platform::log("[nfsmw-drive] spawn=(%.3f,%.3f,%.3f) yaw=%.3f ground=%u z=%.3f\n",
                  initial.position.x, initial.position.y, initial.position.z,
                  initial.yaw, spawn_grounded ? 1u : 0u, spawn_ground);
    open_ = true;
    platform::log("[nfsmw-drive] opened tile=%d,%d resident=%u bytes=%u\n",
                  center.x, center.y, streamed.loaded,
                  static_cast<unsigned>(streamed.resident_bytes));
    return true;
}

void DriveScreen::close() {
    if (open_) {
        drive_scene.stop();
    }
    open_ = false;
    world_scene.close();
    std::memset(world_root_, 0, sizeof(world_root_));
    std::memset(texture_root_, 0, sizeof(texture_root_));
    telemetry_ = {};
}

drive::DriveFrameResult DriveScreen::update(drive::VehicleInput input,
                                             float dt) {
    if (!open_) {
        return {};
    }
    const drive::DriveFrameResult result = drive_scene.update(
        input, dt, current_tile(), false);
    telemetry_.simulation = result;
    if (result.status == drive::DriveFrameStatus::WorldUnavailable) {
        platform::log("[nfsmw-drive] world streaming stopped\n");
    }
    return result;
}

const drive::VehicleState* DriveScreen::player() const {
    return open_ ? drive_scene.runtime().player() : nullptr;
}

std::size_t DriveScreen::texture_hits() const {
    return world_scene.textures().lookup_hits();
}

std::size_t DriveScreen::texture_misses() const {
    return world_scene.textures().lookup_misses();
}

render::WorldCamera DriveScreen::make_camera() const {
    render::WorldCamera camera{};
    const drive::VehicleState* state = player();
    if (state == nullptr) {
        return camera;
    }
    const float behind = 11.0f;
    camera.x = state->position.x - std::sin(state->yaw) * behind;
    camera.y = state->position.y - std::cos(state->yaw) * behind;
    camera.z = state->position.z + 4.2f;
    camera.yaw = state->yaw;
    camera.pitch = -0.12f;
    camera.projection.center_x = static_cast<float>(width_) * 0.5f;
    camera.projection.center_y = static_cast<float>(height_) * 0.5f;
    camera.projection.viewport_width = static_cast<float>(width_);
    camera.projection.viewport_height = static_cast<float>(height_);
    camera.projection.focal_x = static_cast<float>(width_) * 0.82f;
    camera.projection.focal_y = static_cast<float>(height_) * 0.82f;
    camera.projection.near_plane = 0.35f;
    camera.projection.far_plane = 260.0f;
    return camera;
}

void DriveScreen::clear_target() {
    const std::uint32_t sky = 0xff596b79u;
    for (unsigned y = 0; y < height_; ++y) {
        std::uint32_t* row = pixels_ + static_cast<std::size_t>(y) * pitch_;
        for (unsigned x = 0; x < width_; ++x) {
            row[x] = sky;
        }
        float* depth = depth_buffer + static_cast<std::size_t>(y) * width_;
        for (unsigned x = 0; x < width_; ++x) {
            depth[x] = -std::numeric_limits<float>::infinity();
        }
    }
}

render::WorldRenderStats DriveScreen::render() {
    if (!open_) {
        return {};
    }
    clear_target();
    render::RasterTarget target{pixels_, depth_buffer, width_, height_, pitch_};
    const render::WorldRenderStats stats = drive_scene.render(
        target, make_camera());
    ++telemetry_.frame_index;
    telemetry_.render = stats;
    telemetry_.resident_tiles = world_scene.runtime().stream().resident_count();
    telemetry_.resident_tile_bytes = world_scene.runtime().stream().resident_bytes();
    telemetry_.resident_textures = world_scene.textures().resident_count();
    telemetry_.resident_texture_bytes = world_scene.textures().resident_bytes();
    telemetry_.texture_hits = world_scene.textures().lookup_hits();
    telemetry_.texture_misses = world_scene.textures().lookup_misses();
    if (telemetry_.frame_index % 60u == 0u) {
        platform::log(
            "[nfsmw-drive] frame=%u tiles=%u tile_bytes=%u input=%u "
            "queued=%u drawn=%u textures=%u/%u\n",
            static_cast<unsigned>(telemetry_.frame_index),
            static_cast<unsigned>(telemetry_.resident_tiles),
            static_cast<unsigned>(telemetry_.resident_tile_bytes),
            static_cast<unsigned>(stats.input_triangles),
            static_cast<unsigned>(stats.queued_triangles),
            static_cast<unsigned>(stats.drawn_triangles),
            static_cast<unsigned>(telemetry_.texture_hits),
            static_cast<unsigned>(telemetry_.texture_misses));
    }
    // A small fixed reticle makes the first Vita3K integration unmistakable
    // even when the selected spawn tile has no visible scenery in its near
    // plane. It uses no frontend assets and costs four framebuffer writes.
    const unsigned cx = width_ / 2u;
    const unsigned cy = height_ / 2u;
    if (cx < width_ && cy < height_) {
        pixels_[static_cast<std::size_t>(cy) * pitch_ + cx] = 0xffffffffu;
    }
    return stats;
}

} // namespace nfsmw::app
