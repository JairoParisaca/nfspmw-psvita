#include "nfsmw/app/drive_screen.hpp"
#include "nfsmw/app/drive_hud.hpp"
#include "nfsmw/drive/career_runtime.hpp"
#include "nfsmw/drive/opponent_profile.hpp"
#include "nfsmw/drive/race_opponent_grid.hpp"
#include "nfsmw/drive/traffic_vehicle.hpp"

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
constexpr unsigned kTrafficRoadCapacity = 65536;
constexpr unsigned kTrafficAgentCapacity = 32;
constexpr unsigned kPoliceUnitCapacity = 5;
constexpr unsigned kTrafficVehicleModelCapacity = 2;
constexpr unsigned kTrafficVehicleTriangleCapacity = 4096;
constexpr std::size_t kTrafficVehicleAtlasPixels = 512u * 512u;
constexpr unsigned kPlayerVehicleTriangleCapacity = 6000;
constexpr std::size_t kPlayerVehicleAtlasPixels = 512u * 512u;
constexpr unsigned kOpponentVehicleTriangleCapacity = 6000;
constexpr std::size_t kOpponentVehicleAtlasPixels = 512u * 512u;
constexpr unsigned kPoliceVehicleTriangleCapacity = 6000;
constexpr std::size_t kPoliceVehicleAtlasPixels = 512u * 512u;
constexpr unsigned kRacePointCapacity = 4096;
constexpr unsigned kRaceGateCapacity = 32;
constexpr unsigned kEventCapacity = 16;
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
alignas(64) std::uint32_t hud_overlay_pixels[kScreenWidth * kScreenHeight];
alignas(64) drive::TrafficRoad traffic_roads[kTrafficRoadCapacity];
alignas(16) drive::TrafficAgent traffic_agents[kTrafficAgentCapacity];
alignas(16) drive::TrafficGraph traffic_graph(traffic_roads,
                                                kTrafficRoadCapacity);
alignas(16) drive::TrafficSimulation traffic_simulation(
    traffic_agents, kTrafficAgentCapacity, &traffic_graph);
alignas(64) drive::TrafficVehicleTriangle traffic_vehicle_triangles[
    kTrafficVehicleModelCapacity][kTrafficVehicleTriangleCapacity];
alignas(64) std::uint32_t traffic_vehicle_atlases[
    kTrafficVehicleModelCapacity][kTrafficVehicleAtlasPixels];
alignas(16) std::uint8_t traffic_vehicle_parts[
    kTrafficVehicleModelCapacity][kTrafficVehicleTriangleCapacity];
alignas(16) drive::TrafficVehiclePack traffic_vehicle_models[
    kTrafficVehicleModelCapacity] = {
        drive::TrafficVehiclePack(traffic_vehicle_triangles[0],
                                  kTrafficVehicleTriangleCapacity,
                                  traffic_vehicle_atlases[0],
                                  kTrafficVehicleAtlasPixels,
                                  traffic_vehicle_parts[0],
                                  kTrafficVehicleTriangleCapacity),
        drive::TrafficVehiclePack(traffic_vehicle_triangles[1],
                                  kTrafficVehicleTriangleCapacity,
                                  traffic_vehicle_atlases[1],
                                  kTrafficVehicleAtlasPixels,
                                  traffic_vehicle_parts[1],
                                  kTrafficVehicleTriangleCapacity),
    };
alignas(64) drive::TrafficVehicleTriangle player_vehicle_triangles[
    kPlayerVehicleTriangleCapacity];
alignas(64) std::uint32_t player_vehicle_atlas[kPlayerVehicleAtlasPixels];
alignas(16) std::uint8_t player_vehicle_parts[kPlayerVehicleTriangleCapacity];
alignas(16) drive::TrafficVehiclePack player_vehicle_model(
    player_vehicle_triangles, kPlayerVehicleTriangleCapacity,
    player_vehicle_atlas, kPlayerVehicleAtlasPixels,
    player_vehicle_parts, kPlayerVehicleTriangleCapacity);
alignas(64) drive::TrafficVehicleTriangle opponent_vehicle_triangles[
    kOpponentVehicleTriangleCapacity];
alignas(64) std::uint32_t opponent_vehicle_atlas[
    kOpponentVehicleAtlasPixels];
alignas(16) std::uint8_t opponent_vehicle_parts[
    kOpponentVehicleTriangleCapacity];
alignas(16) drive::TrafficVehiclePack opponent_vehicle_model(
    opponent_vehicle_triangles, kOpponentVehicleTriangleCapacity,
    opponent_vehicle_atlas, kOpponentVehicleAtlasPixels,
    opponent_vehicle_parts, kOpponentVehicleTriangleCapacity);
alignas(64) drive::TrafficVehicleTriangle police_vehicle_triangles[
    kPoliceVehicleTriangleCapacity];
alignas(64) std::uint32_t police_vehicle_atlas[kPoliceVehicleAtlasPixels];
alignas(16) std::uint8_t police_vehicle_parts[kPoliceVehicleTriangleCapacity];
alignas(16) drive::TrafficVehiclePack police_vehicle_model(
    police_vehicle_triangles, kPoliceVehicleTriangleCapacity,
    police_vehicle_atlas, kPoliceVehicleAtlasPixels,
    police_vehicle_parts, kPoliceVehicleTriangleCapacity);
alignas(16) drive::Point3 race_points[kRacePointCapacity];
alignas(16) float race_lengths[kRacePointCapacity];
alignas(16) drive::RaceGate race_gates[kRaceGateCapacity];
alignas(16) drive::RaceRoute race_route(
    race_points, kRacePointCapacity, race_lengths, kRacePointCapacity,
    race_gates, kRaceGateCapacity);
alignas(16) drive::RaceRuntime race_runtime;
alignas(16) drive::EventDescriptor event_descriptors[kEventCapacity];
alignas(16) drive::EventCatalog event_catalog(event_descriptors,
                                               kEventCapacity);
alignas(16) drive::EventBarrierDescriptor event_barrier_descriptors[
    kEventCapacity];
alignas(16) drive::EventBarrierCatalog event_barrier_catalog(
    event_barrier_descriptors, kEventCapacity);
alignas(16) drive::CareerRuntime career_runtime;
alignas(16) drive::PoliceUnit police_units[kPoliceUnitCapacity];
alignas(16) drive::PursuitRuntime pursuit_runtime(
    police_units, kPoliceUnitCapacity, &traffic_graph);
alignas(16) drive::RaceOpponentGridRuntime race_opponent_grid_runtime;
drive::RaceOpponentRuntime& race_opponent_runtime =
    race_opponent_grid_runtime.primary();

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

alignas(16) drive::DriveScene drive_scene(&world_scene, &race_runtime,
                                          &traffic_simulation);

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

bool path_file_exists(const char* file_path) {
    if (file_path == nullptr || file_path[0] == '\0') {
        return false;
    }
    const platform::FileHandle file = platform::open_file(
        file_path, platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    platform::close_file(file);
    return true;
}

bool join_path(const char* directory, const char* name, char* output,
               std::size_t capacity) {
    if (directory == nullptr || name == nullptr || output == nullptr ||
        capacity == 0) {
        return false;
    }
    const int written = std::snprintf(output, capacity, "%s/%s", directory,
                                      name);
    return written > 0 && static_cast<std::size_t>(written) < capacity;
}

bool sibling_path(const char* path, const char* name, char* output,
                  std::size_t capacity) {
    char parent[256]{};
    return path_directory(path, parent, sizeof(parent)) &&
        join_path(parent, name, output, capacity);
}

unsigned load_traffic_vehicle_models(const char* world_root) {
    static const char* const names[kTrafficVehicleModelCapacity] = {
        "TRAF4DSEDA", "TRAFTAXI"};
    unsigned loaded = 0;
    for (unsigned index = 0; index < kTrafficVehicleModelCapacity; ++index) {
        char directory[320]{};
        const int written = std::snprintf(directory, sizeof(directory),
                                          "%s/TRAFFIC/%s", world_root,
                                          names[index]);
        if (written <= 0 || static_cast<std::size_t>(written) >=
                                sizeof(directory)) {
            traffic_vehicle_models[index].clear();
            continue;
        }
        if (traffic_vehicle_models[index].load(directory)) {
            ++loaded;
            platform::log("[nfsmw-drive] traffic model=%s triangles=%u\n",
                          names[index], static_cast<unsigned>(
                              traffic_vehicle_models[index].triangle_count()));
        } else {
            platform::log("[nfsmw-drive] traffic model absent=%s; billboard fallback\n",
                          names[index]);
        }
    }
    return loaded;
}

bool load_opponent_vehicle_model(
    const char* world_root, const drive::EventDescriptor* event) {
    opponent_vehicle_model.clear();
    if (world_root == nullptr || world_root[0] == '\0') {
        return false;
    }
    // Prefer the source car associated with the active rival and fall back to
    // MUSTANGGT when a per-opponent pack is not present. The procedural
    // renderer remains the final fallback.
    const char* preferred = "MUSTANGGT";
    if (event != nullptr) {
        if (std::strcmp(event->opponent, "RONNIE") == 0) {
            preferred = "SUPRA";
        } else if (std::strcmp(event->opponent, "BULL") == 0) {
            preferred = "SLR";
        }
    }
    // Prefer the source PresetRide when a converted pack uses the original
    // name. The authored rival aliases and generic converted models remain
    // fallbacks, so adding a new preset never changes the fixed arrays or
    // breaks packs produced before the profile sidecar existed.
    const char* profile_preset = event != nullptr &&
        event->profile_valid && event->opponent_preset[0] != '\0'
        ? event->opponent_preset : nullptr;
    const char* candidates[] = {
        profile_preset, preferred, "MUSTANGGT", "SUPRA", "SLR", "RAZOR",
        "RONNIE", "BULL", "ROG", "WEBSTER",
    };
    constexpr std::size_t kCandidateCount = sizeof(candidates) /
        sizeof(candidates[0]);
    for (std::size_t index = 0; index < kCandidateCount; ++index) {
        const char* relative_name = candidates[index];
        if (relative_name == nullptr || relative_name[0] == '\0') {
            continue;
        }
        bool duplicate = false;
        for (std::size_t prior = 0; prior < index; ++prior) {
            duplicate = duplicate || std::strcmp(candidates[prior],
                                                  relative_name) == 0;
        }
        if (duplicate) {
            continue;
        }
        char directory[320]{};
        const int written = std::snprintf(directory, sizeof(directory),
                                          "%s/OPPONENTS/%s", world_root,
                                          relative_name);
        if (written <= 0 || static_cast<std::size_t>(written) >=
                                sizeof(directory)) {
            continue;
        }
        if (opponent_vehicle_model.load(directory)) {
            platform::log("[nfsmw-drive] opponent model=%s triangles=%u\n",
                          relative_name, static_cast<unsigned>(
                              opponent_vehicle_model.triangle_count()));
            return true;
        }
    }
    platform::log("[nfsmw-drive] opponent model absent; procedural fallback\n");
    return false;
}

bool load_police_vehicle_model(const char* world_root) {
    police_vehicle_model.clear();
    if (world_root == nullptr || world_root[0] == '\0') {
        return false;
    }
    char directory[320]{};
    const int written = std::snprintf(directory, sizeof(directory),
                                      "%s/POLICE/COPMIDSIZE", world_root);
    if (written <= 0 || static_cast<std::size_t>(written) >=
                           sizeof(directory) ||
        !police_vehicle_model.load(directory)) {
        platform::log("[nfsmw-drive] police model absent; procedural fallback\n");
        return false;
    }
    platform::log("[nfsmw-drive] police model=COPMIDSIZE triangles=%u\n",
                  static_cast<unsigned>(police_vehicle_model.triangle_count()));
    return true;
}

float triangle_center(const world::TilePackTriangle& triangle,
                      unsigned axis) {
    return (triangle.position[axis] + triangle.position[axis + 3u] +
            triangle.position[axis + 6u]) / 3.0f;
}

bool project_world_point(const render::WorldCamera& camera,
                         const float (&world)[3],
                         render::ScreenVertex& projected) {
    const float cosine_yaw = std::cos(camera.yaw);
    const float sine_yaw = std::sin(camera.yaw);
    const float cosine_pitch = std::cos(camera.pitch);
    const float sine_pitch = std::sin(camera.pitch);
    const float dx = world[0] - camera.x;
    const float dy = world[1] - camera.y;
    const float dz = world[2] - camera.z;
    render::CameraVertex view{};
    view.x = dx * cosine_yaw - dy * sine_yaw;
    const float forward = dx * sine_yaw + dy * cosine_yaw;
    view.y = dz * cosine_pitch - forward * sine_pitch;
    view.z = forward * cosine_pitch + dz * sine_pitch;
    if (!render::project_vertex(view, camera.projection, projected)) {
        return false;
    }
    projected.depth = 1.0f / view.z;
    return std::isfinite(projected.depth);
}

void overlay_rect(render::RasterTarget target, int left, int top, int width,
                  int height, std::uint32_t color) {
    if (target.pixels == nullptr || target.width == 0 || target.height == 0 ||
        width <= 0 || height <= 0) {
        return;
    }
    const int right = left + width;
    const int bottom = top + height;
    const int clipped_left = left < 0 ? 0 : left;
    const int clipped_top = top < 0 ? 0 : top;
    const int clipped_right = right > static_cast<int>(target.width)
        ? static_cast<int>(target.width) : right;
    const int clipped_bottom = bottom > static_cast<int>(target.height)
        ? static_cast<int>(target.height) : bottom;
    for (int y = clipped_top; y < clipped_bottom; ++y) {
        std::uint32_t* row = target.pixels +
            static_cast<std::size_t>(y) * target.pitch;
        for (int x = clipped_left; x < clipped_right; ++x) {
            row[x] = color;
        }
    }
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
    traffic_path_[0] = '\0';
    char resolved_traffic[sizeof(traffic_path_)]{};
    if (assets::resolve_data_path("WORLD/traffic.nft", resolved_traffic,
                                  sizeof(resolved_traffic)) &&
        path_file_exists(resolved_traffic)) {
        std::snprintf(traffic_path_, sizeof(traffic_path_), "%s",
                      resolved_traffic);
        platform::log("[nfsmw-drive] traffic graph: %s\n", traffic_path_);
    } else {
        platform::log("[nfsmw-drive] traffic graph absent; free roam only\n");
    }
    race_path_[0] = '\0';
    char resolved_race[sizeof(race_path_)]{};
    if (assets::resolve_data_path("WORLD/first.nfr", resolved_race,
                                  sizeof(resolved_race)) &&
        path_file_exists(resolved_race)) {
        std::snprintf(race_path_, sizeof(race_path_), "%s", resolved_race);
        platform::log("[nfsmw-drive] race route: %s\n", race_path_);
    } else {
        platform::log("[nfsmw-drive] race route absent; free roam only\n");
    }
    event_path_[0] = '\0';
    char resolved_event[sizeof(event_path_)]{};
    if (assets::resolve_data_path("WORLD/events.nfe", resolved_event,
                                  sizeof(resolved_event)) &&
        path_file_exists(resolved_event)) {
        std::snprintf(event_path_, sizeof(event_path_), "%s", resolved_event);
        platform::log("[nfsmw-drive] event catalog: %s\n", event_path_);
    } else {
        platform::log("[nfsmw-drive] event catalog absent; quick race only\n");
    }
    player_path_[0] = '\0';
    char resolved_player[sizeof(player_path_)]{};
    char player_directory[sizeof(player_path_)]{};
    if (assets::resolve_data_path(
            "WORLD/PLAYER/BMWM3GTRE46/car.nfc", resolved_player,
            sizeof(resolved_player)) &&
        path_directory(resolved_player, player_directory,
                       sizeof(player_directory))) {
        std::snprintf(player_path_, sizeof(player_path_), "%s",
                      player_directory);
        platform::log("[nfsmw-drive] player vehicle: %s\n", player_path_);
    } else {
        platform::log("[nfsmw-drive] player vehicle absent; world-only drive\n");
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
    char resolved_traffic[sizeof(traffic_path_)]{};
    char resolved_race[sizeof(race_path_)]{};
    char resolved_player[sizeof(player_path_)]{};
    char resolved_event[sizeof(event_path_)]{};
    std::memcpy(resolved_world, world_root_, sizeof(resolved_world));
    std::memcpy(resolved_texture, texture_root_, sizeof(resolved_texture));
    std::memcpy(resolved_traffic, traffic_path_, sizeof(resolved_traffic));
    std::memcpy(resolved_race, race_path_, sizeof(resolved_race));
    std::memcpy(resolved_player, player_path_, sizeof(resolved_player));
    std::memcpy(resolved_event, event_path_, sizeof(resolved_event));
    return open_at(resolved_world, resolved_texture[0] != '\0'
        ? resolved_texture : nullptr,
        resolved_traffic[0] != '\0' ? resolved_traffic : nullptr,
        resolved_race[0] != '\0' ? resolved_race : nullptr,
        resolved_player[0] != '\0' ? resolved_player : nullptr,
        resolved_event[0] != '\0' ? resolved_event : nullptr);
}

bool DriveScreen::open_at(const char* world_root, const char* texture_root,
                          const char* traffic_path,
                          const char* race_path,
                          const char* player_path,
                          const char* event_path) {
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
    const int traffic_length = traffic_path == nullptr ? 0 : std::snprintf(
        traffic_path_, sizeof(traffic_path_), "%s", traffic_path);
    const int race_length = race_path == nullptr ? 0 : std::snprintf(
        race_path_, sizeof(race_path_), "%s", race_path);
    const int player_length = player_path == nullptr ? 0 : std::snprintf(
        player_path_, sizeof(player_path_), "%s", player_path);
    const int event_length = event_path == nullptr ? 0 : std::snprintf(
        event_path_, sizeof(event_path_), "%s", event_path);
    if (world_length <= 0 || static_cast<std::size_t>(world_length) >=
            sizeof(world_root_) || texture_length < 0 ||
        static_cast<std::size_t>(texture_length) >= sizeof(texture_root_) ||
        traffic_length < 0 ||
        static_cast<std::size_t>(traffic_length) >= sizeof(traffic_path_) ||
        race_length < 0 ||
        static_cast<std::size_t>(race_length) >= sizeof(race_path_) ||
        player_length < 0 ||
        static_cast<std::size_t>(player_length) >= sizeof(player_path_) ||
        event_length < 0 ||
        static_cast<std::size_t>(event_length) >= sizeof(event_path_)) {
        close();
        return false;
    }
    career_save_path_[0] = '\0';
    (void)sibling_path(world_root_, "save", career_save_path_,
                       sizeof(career_save_path_));
    if (player_path_[0] == '\0') {
        char candidate[sizeof(player_path_)]{};
        char candidate_file[sizeof(player_path_)]{};
        const int written = std::snprintf(
            candidate, sizeof(candidate), "%s/PLAYER/BMWM3GTRE46",
            world_root_);
        if (written > 0 && static_cast<std::size_t>(written) <
                sizeof(candidate) &&
            join_path(candidate, "car.nfc", candidate_file,
                      sizeof(candidate_file)) && path_file_exists(candidate_file)) {
            std::snprintf(player_path_, sizeof(player_path_), "%s", candidate);
        }
    }
    player_vehicle_model.clear();
    if (player_path_[0] != '\0' && player_vehicle_model.load(player_path_)) {
        platform::log("[nfsmw-drive] player vehicle triangles=%u\n",
                      static_cast<unsigned>(player_vehicle_model.triangle_count()));
    } else if (player_path_[0] != '\0') {
        platform::log("[nfsmw-drive] player vehicle invalid; world-only drive\n");
        player_path_[0] = '\0';
    }
    event_catalog.clear();
    event_barrier_catalog.clear();
    career_runtime.reset();
    if (event_path_[0] == '\0') {
        char candidate[sizeof(event_path_)]{};
        if (join_path(world_root_, "events.nfe", candidate,
                      sizeof(candidate)) && path_file_exists(candidate)) {
            std::snprintf(event_path_, sizeof(event_path_), "%s", candidate);
        }
    }
    if (event_path_[0] != '\0' && event_catalog.load(event_path_) &&
        career_runtime.start(event_catalog)) {
        if (career_save_path_[0] != '\0') {
            drive::CareerSaveRecord saved{};
            const drive::CareerStoreStatus status =
                career_store_.load(career_save_path_, saved);
            if (status == drive::CareerStoreStatus::Loaded) {
                drive::CareerState restored{};
                restored.current_event = saved.current_event;
                restored.completed_mask = saved.completed_mask;
                restored.wins = saved.wins;
                restored.attempts = saved.attempts;
                restored.status = static_cast<drive::CareerStatus>(
                    saved.status);
                if (career_runtime.restore(event_catalog, restored)) {
                    telemetry_.career_save_loaded = true;
                } else {
                    platform::log("[nfsmw-drive] career save state rejected; starting fresh\n");
                }
            } else if (status == drive::CareerStoreStatus::Invalid) {
                platform::log("[nfsmw-drive] career save invalid; starting fresh\n");
            }
        }
        char event_directory[sizeof(event_path_)]{};
        char barrier_path[sizeof(event_path_)]{};
        if (path_directory(event_path_, event_directory,
                           sizeof(event_directory)) &&
            join_path(event_directory, "events.nfb", barrier_path,
                      sizeof(barrier_path)) && path_file_exists(barrier_path)) {
            if (!event_barrier_catalog.load(barrier_path)) {
                event_barrier_catalog.clear();
                platform::log("[nfsmw-drive] invalid event barriers; ignored\n");
            }
        }
        const drive::EventDescriptor* event = career_runtime.current_event();
        platform::log("[nfsmw-drive] career events=%u current=%s opponent=%s\n",
                      static_cast<unsigned>(event_catalog.count()),
                      event != nullptr ? event->id : "none",
                      event != nullptr ? event->opponent : "none");
    } else if (event_path_[0] != '\0') {
        event_catalog.clear();
        event_barrier_catalog.clear();
        career_runtime.reset();
        event_path_[0] = '\0';
        platform::log("[nfsmw-drive] invalid event catalog; quick race only\n");
    }
    (void)load_opponent_vehicle_model(world_root_,
                                      career_runtime.current_event());
    (void)load_police_vehicle_model(world_root_);
    // Generated traffic models are optional. Keep the simulation usable with
    // only NFTR by retaining the colored billboard fallback below.
    (void)load_traffic_vehicle_models(world_root_);
    if (traffic_path_[0] == '\0') {
        char candidate[sizeof(traffic_path_)]{};
        if (join_path(world_root_, "traffic.nft", candidate,
                      sizeof(candidate)) && path_file_exists(candidate)) {
            std::snprintf(traffic_path_, sizeof(traffic_path_), "%s",
                          candidate);
        }
    }
    if (race_path_[0] == '\0') {
        char candidate[sizeof(race_path_)]{};
        const drive::EventDescriptor* event = career_runtime.current_event();
        const char* route = event != nullptr && event->route[0] != '\0'
            ? event->route : "first.nfr";
        if (join_path(world_root_, route, candidate,
                      sizeof(candidate)) && path_file_exists(candidate)) {
            std::snprintf(race_path_, sizeof(race_path_), "%s", candidate);
        }
    }
    if (!world_scene.open(world_root_, texture_root)) {
        platform::log("[nfsmw-drive] world pack could not be opened: %s\n",
                      world_root_);
        return false;
    }
    race_route.clear();
    const bool has_race = race_path_[0] != '\0' &&
        race_route.load(race_path_);
    if (race_path_[0] != '\0' && !has_race) {
        platform::log("[nfsmw-drive] invalid race route; using free roam\n");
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
    world::TileCoord center{spawn_entry->x, spawn_entry->y};
    if (has_race && race_route.point(0) != nullptr) {
        const drive::Point3& start = *race_route.point(0);
        center = {static_cast<int>(std::floor(start.x / 128.0f)),
                  static_cast<int>(std::floor(start.y / 128.0f))};
        if (reader.find(center) == nullptr) {
            race_route.clear();
        }
    }
    event_barrier_runtime_.clear();
    const drive::EventBarrierDescriptor* initial_barriers =
        current_event_barriers();
    if (race_route.loaded() && initial_barriers != nullptr &&
        !event_barrier_runtime_.bind(*initial_barriers, race_route)) {
        platform::log("[nfsmw-drive] event barrier markers invalid; ignored\n");
    }
    const world::TileUpdateResult streamed = world_scene.update(center, true);
    if (!streamed.success) {
        platform::log("[nfsmw-drive] initial stream failed at tile %d,%d\n",
                      center.x, center.y);
        world_scene.close();
        return false;
    }
    drive::VehicleState initial{};
    const bool initial_ok = race_route.loaded()
        ? (career_runtime.current_event() != nullptr
            ? career_runtime.begin_event() &&
              drive_scene.start_race(race_route, center, initial)
            : drive_scene.start_race(race_route, center, initial))
        : (choose_spawn(center, initial) &&
           drive_scene.start_free_roam(center, initial));
    if (!initial_ok) {
        world_scene.close();
        race_route.clear();
        return false;
    }
    traffic_graph.clear();
    pursuit_runtime.stop();
    pursuit_started_ = false;
    if (traffic_path_[0] != '\0' && traffic_graph.load(traffic_path_)) {
        std::uint32_t seed = 0x4e46534du;
        const drive::VehicleState* player_state = drive_scene.runtime().player();
        unsigned spawned = 0;
        if (player_state != nullptr) {
            for (unsigned attempt = 0; attempt < kTrafficAgentCapacity; ++attempt) {
                const unsigned model = attempt % kTrafficVehicleModelCapacity;
                if (traffic_simulation.spawn_auto(
                        *player_state, seed, {}, model,
                        world::WorldRuntime::ground_query, &world_scene.runtime())) {
                    ++spawned;
                }
                if (spawned == 8u) {
                    break;
                }
            }
        }
        platform::log("[nfsmw-drive] traffic roads=%u agents=%u\n",
                      static_cast<unsigned>(traffic_graph.road_count()),
                      spawned);
        if (spawned != 0u) {
            const drive::TrafficAgent* first_agent = traffic_simulation.agent(0);
            if (first_agent != nullptr && first_agent->active) {
                platform::log("[nfsmw-drive] traffic_agent0=(%.2f,%.2f,%.2f) "
                              "road=%u amount=%.3f\n",
                              first_agent->vehicle.position.x,
                              first_agent->vehicle.position.y,
                              first_agent->vehicle.position.z,
                              static_cast<unsigned>(first_agent->road_index),
                              first_agent->road_amount);
            }
        }
    } else {
        traffic_graph.clear();
    }
    const drive::VehicleState* active_player = drive_scene.runtime().player();
    if (active_player == nullptr) {
        drive_scene.stop();
        world_scene.close();
        race_route.clear();
        return false;
    }
    pursuit_runtime.stop();
    pursuit_started_ = false;
    race_opponent_grid_runtime.stop();
    rival_started_ = false;
    const drive::EventDescriptor* active_event = career_runtime.current_event();
    if (active_event != nullptr &&
        active_event->kind == drive::EventKind::Pursuit &&
        traffic_graph.loaded()) {
        const std::uint32_t event_seed = 0x50525354u +
            static_cast<std::uint32_t>(career_runtime.state().current_event);
        pursuit_started_ = pursuit_runtime.start(*active_player, event_seed,
                                                  1.0f);
        platform::log("[nfsmw-drive] pursuit event=%s started=%u\n",
                      active_event->id, pursuit_started_ ? 1u : 0u);
    }
    if (race_route.loaded()) {
        // Pursuit events can still carry authored Opponents. Keep the race
        // grid independent from the police controller so both source systems
        // can run when the event contains both references.
        rival_started_ = race_opponent_grid_runtime.start(
            race_route, active_event);
        platform::log("[nfsmw-drive] race rivals started=%u count=%u\n",
                      rival_started_ ? 1u : 0u,
                      static_cast<unsigned>(race_opponent_grid_runtime.count()));
    }
    float spawn_ground = 0.0f;
    const bool spawn_grounded = world_scene.ground(
        active_player->position.x, active_player->position.y,
        active_player->position.z,
        &spawn_ground);
    platform::log("[nfsmw-drive] spawn=(%.3f,%.3f,%.3f) yaw=%.3f ground=%u z=%.3f\n",
                  active_player->position.x, active_player->position.y,
                  active_player->position.z, active_player->yaw,
                  spawn_grounded ? 1u : 0u, spawn_ground);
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
    std::memset(traffic_path_, 0, sizeof(traffic_path_));
    std::memset(race_path_, 0, sizeof(race_path_));
    std::memset(player_path_, 0, sizeof(player_path_));
    std::memset(event_path_, 0, sizeof(event_path_));
    std::memset(career_save_path_, 0, sizeof(career_save_path_));
    std::memset(traffic_wheel_angles_, 0, sizeof(traffic_wheel_angles_));
    std::memset(police_wheel_angles_, 0, sizeof(police_wheel_angles_));
    player_wheel_angle_ = 0.0f;
    rival_wheel_angle_ = 0.0f;
    traffic_graph.clear();
    pursuit_runtime.stop();
    pursuit_started_ = false;
    race_opponent_grid_runtime.stop();
    rival_started_ = false;
    for (unsigned model = 0; model < kTrafficVehicleModelCapacity; ++model) {
        traffic_vehicle_models[model].clear();
    }
    player_vehicle_model.clear();
    opponent_vehicle_model.clear();
    police_vehicle_model.clear();
    std::memset(traffic_vehicle_parts, 0, sizeof(traffic_vehicle_parts));
    race_route.clear();
    event_barrier_runtime_.clear();
    event_catalog.clear();
    event_barrier_catalog.clear();
    career_runtime.reset();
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
    drive::VehicleState* active_player =
        drive_scene.runtime().mutable_player_state();
    if (pursuit_started_ && active_player != nullptr) {
        pursuit_runtime.update(*active_player, dt,
                               world::WorldRuntime::ground_query,
                               &world_scene.runtime());
    }
    if (rival_started_ && active_player != nullptr) {
        const drive::RaceRuntimeState* race =
            drive_scene.runtime().race_state();
        race_opponent_grid_runtime.update(
            *active_player, race != nullptr ? race->route_distance : 0.0f,
            dt, world::WorldRuntime::ground_query, &world_scene.runtime());
    }
    if (std::isfinite(dt) && dt > 0.0f) {
        const drive::VehicleState* player_state = drive_scene.runtime().player();
        const float player_radius = player_vehicle_model.metadata().wheel_radius;
        if (player_state != nullptr && player_vehicle_model.loaded() &&
            player_radius > 0.001f) {
            player_wheel_angle_ = std::fmod(
                player_wheel_angle_ + player_state->speed * dt / player_radius,
                6.28318530717958647692f);
        }
        const drive::RaceOpponentState& rival_state =
            race_opponent_runtime.state();
        const float rival_radius = opponent_vehicle_model.metadata().wheel_radius;
        if (rival_started_ && opponent_vehicle_model.loaded() &&
            rival_radius > 0.001f) {
            rival_wheel_angle_ = std::fmod(
                rival_wheel_angle_ + rival_state.vehicle.speed * dt /
                    rival_radius, 6.28318530717958647692f);
        }
        for (unsigned index = 0; index < kTrafficAgentCapacity; ++index) {
            const drive::TrafficAgent* agent = traffic_simulation.agent(index);
            if (agent == nullptr) {
                traffic_wheel_angles_[index] = 0.0f;
                continue;
            }
            const drive::TrafficVehiclePack& model = traffic_vehicle_models[
                agent->model % kTrafficVehicleModelCapacity];
            const float radius = model.metadata().wheel_radius;
            if (model.loaded() && radius > 0.001f) {
                traffic_wheel_angles_[index] = std::fmod(
                    traffic_wheel_angles_[index] +
                        agent->vehicle.speed * dt / radius,
                    6.28318530717958647692f);
            }
        }
        for (unsigned index = 0; index < kPoliceUnitCapacity; ++index) {
            const drive::PoliceUnit* unit = pursuit_runtime.unit(index);
            const float radius = police_vehicle_model.metadata().wheel_radius;
            if (unit != nullptr && police_vehicle_model.loaded() &&
                radius > 0.001f) {
                police_wheel_angles_[index] = std::fmod(
                    police_wheel_angles_[index] +
                        unit->vehicle.speed * dt / radius,
                    6.28318530717958647692f);
            }
        }
    }
    if (race_route.loaded()) {
        const drive::RaceRuntimeState* race =
            drive_scene.runtime().race_state();
        if (race != nullptr) {
            telemetry_.race_active = race->status == drive::RaceStatus::Running;
            telemetry_.race_distance = race->route_distance;
            telemetry_.race_gate = race->next_gate_index;
            telemetry_.race_lap = race->lap;
        }
    }
    telemetry_.event_catalog_loaded = event_catalog.loaded();
    telemetry_.event_barriers_loaded = event_barrier_catalog.loaded();
    telemetry_.event_barrier_count = 0;
    telemetry_.event_barrier_active_count = 0;
    telemetry_.event_barrier_mapped_count = 0;
    const drive::EventBarrierDescriptor* active_barriers =
        current_event_barriers();
    if (active_barriers != nullptr) {
        telemetry_.event_barrier_count = active_barriers->count;
        for (std::size_t index = 0; index < active_barriers->count; ++index) {
            telemetry_.event_barrier_active_count +=
                active_barriers->active[index] != 0u ? 1u : 0u;
        }
    }
    telemetry_.event_barrier_markers = event_barrier_runtime_.count();
    telemetry_.event_barrier_positions_provisional =
        event_barrier_runtime_.provisional();
    if (event_barrier_runtime_.bound()) {
        telemetry_.event_barrier_count = event_barrier_runtime_.count();
        telemetry_.event_barrier_active_count =
            event_barrier_runtime_.active_count();
        telemetry_.event_barrier_mapped_count =
            event_barrier_runtime_.mapped_count();
    }
    const drive::CareerState& career = career_runtime.state();
    telemetry_.career_event = career.current_event;
    telemetry_.career_completed_mask = career.completed_mask;
    telemetry_.career_wins = career.wins;
    telemetry_.career_attempts = career.attempts;
    telemetry_.pursuit_units = pursuit_runtime.active_count();
    telemetry_.pursuit_heat = pursuit_runtime.state().heat;
    telemetry_.pursuit_status = pursuit_runtime.state().status;
    telemetry_.rival_progress = race_opponent_runtime.state().route_distance;
    telemetry_.rival_speed = race_opponent_runtime.state().vehicle.speed;
    telemetry_.rival_lap = race_opponent_runtime.state().lap;
    telemetry_.rival_recoveries = race_opponent_runtime.state().recoveries;
    telemetry_.rival_count = race_opponent_grid_runtime.count();
    telemetry_.rival_active_count = race_opponent_grid_runtime.active_count();
    const drive::EventDescriptor* rival_event = career_runtime.current_event();
    telemetry_.rival_profile_loaded = rival_event != nullptr &&
        rival_event->profile_valid;
    telemetry_.rival_difficulty_level = rival_event != nullptr
        ? rival_event->difficulty_level : -1;
    telemetry_.rival_skill_level = rival_event != nullptr
        ? rival_event->opponent_skill_level : -1;
    std::memset(telemetry_.rival_preset, 0,
                sizeof(telemetry_.rival_preset));
    if (rival_event != nullptr) {
        std::snprintf(telemetry_.rival_preset,
                      sizeof(telemetry_.rival_preset), "%s",
                      rival_event->opponent_preset);
    }
    telemetry_.rival_status = race_opponent_runtime.state().status;
    telemetry_.opponent_vehicle_loaded = opponent_vehicle_model.loaded();
    telemetry_.opponent_vehicle_triangles = opponent_vehicle_model.triangle_count();
    telemetry_.police_vehicle_loaded = police_vehicle_model.loaded();
    telemetry_.police_vehicle_triangles = police_vehicle_model.triangle_count();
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

bool DriveScreen::traffic_loaded() const { return traffic_graph.loaded(); }

std::size_t DriveScreen::traffic_roads() const {
    return traffic_graph.road_count();
}

std::size_t DriveScreen::traffic_models_loaded() const {
    std::size_t count = 0;
    for (unsigned model = 0; model < kTrafficVehicleModelCapacity; ++model) {
        if (traffic_vehicle_models[model].loaded()) {
            ++count;
        }
    }
    return count;
}

std::size_t DriveScreen::traffic_model_triangles() const {
    std::size_t count = 0;
    for (unsigned model = 0; model < kTrafficVehicleModelCapacity; ++model) {
        count += traffic_vehicle_models[model].triangle_count();
    }
    return count;
}

bool DriveScreen::player_vehicle_loaded() const {
    return player_vehicle_model.loaded();
}

std::size_t DriveScreen::player_vehicle_triangles() const {
    return player_vehicle_model.triangle_count();
}

bool DriveScreen::opponent_vehicle_loaded() const {
    return opponent_vehicle_model.loaded();
}

std::size_t DriveScreen::opponent_vehicle_triangles() const {
    return opponent_vehicle_model.triangle_count();
}

bool DriveScreen::race_loaded() const { return race_route.loaded(); }

bool DriveScreen::event_catalog_loaded() const {
    return event_catalog.loaded();
}

bool DriveScreen::event_barriers_loaded() const {
    return event_barrier_catalog.loaded();
}

const drive::EventBarrierDescriptor* DriveScreen::current_event_barriers() const {
    const drive::EventDescriptor* event = career_runtime.current_event();
    return event_barrier_catalog.loaded() && event != nullptr
        ? event_barrier_catalog.find(event->id) : nullptr;
}

const drive::EventDescriptor* DriveScreen::current_event() const {
    return career_runtime.current_event();
}

bool DriveScreen::complete_event(bool player_won) {
    if (!event_catalog.loaded() || !race_route.loaded()) {
        return false;
    }
    const drive::RaceRuntimeState* race =
        drive_scene.runtime().race_state();
    if (race == nullptr || race->status != drive::RaceStatus::Finished) {
        return false;
    }
    const std::size_t completed_event = career_runtime.state().current_event;
    const float elapsed_seconds = race->elapsed_seconds;
    const bool completed = career_runtime.complete_event(player_won);
    event_barrier_runtime_.clear();
    const drive::EventBarrierDescriptor* next_barriers =
        current_event_barriers();
    if (next_barriers != nullptr &&
        !event_barrier_runtime_.bind(*next_barriers, race_route)) {
        platform::log("[nfsmw-drive] next event barrier markers invalid; ignored\n");
    }
    const drive::CareerState& career = career_runtime.state();
    telemetry_.career_event = career.current_event;
    telemetry_.career_completed_mask = career.completed_mask;
    telemetry_.career_wins = career.wins;
    telemetry_.career_attempts = career.attempts;
    if (completed && career_save_path_[0] != '\0') {
        drive::CareerSaveRecord record{};
        drive::CareerSaveRecord previous{};
        if (career_store_.load(career_save_path_, previous) ==
                drive::CareerStoreStatus::Loaded) {
            record = previous;
        }
        if (record.alias[0] == '\0') {
            std::snprintf(record.alias, sizeof(record.alias), "%s",
                          career_alias_);
        }
        record.current_event = career.current_event;
        record.completed_mask = career.completed_mask;
        record.wins = career.wins;
        record.attempts = career.attempts;
        record.status = static_cast<std::uint8_t>(career.status);
        if (player_won && completed_event < 5u &&
            std::isfinite(elapsed_seconds) && elapsed_seconds > 0.0f) {
            const std::uint32_t milliseconds = static_cast<std::uint32_t>(
                std::fmin(3600000.0f, elapsed_seconds * 1000.0f));
            if (milliseconds != 0u &&
                (record.best_time_ms[completed_event] == 0u ||
                 milliseconds < record.best_time_ms[completed_event])) {
                record.best_time_ms[completed_event] = milliseconds;
            }
        }
        if (!career_store_.save(career_save_path_, record)) {
            telemetry_.career_save_write_failed = true;
            platform::log("[nfsmw-drive] career save write failed: %s\n",
                          career_save_path_);
        }
    }
    return completed;
}

bool DriveScreen::pursuit_active() const {
    return pursuit_started_ &&
        pursuit_runtime.state().status != drive::PursuitStatus::Inactive &&
        pursuit_runtime.state().status != drive::PursuitStatus::Escaped &&
        pursuit_runtime.state().status != drive::PursuitStatus::Busted;
}

bool DriveScreen::rival_active() const {
    return rival_started_ && race_opponent_runtime.active();
}

render::WorldCamera DriveScreen::make_camera() const {
    render::WorldCamera camera{};
    const drive::VehicleState* state = player();
    if (state == nullptr) {
        return camera;
    }
    const float behind = 11.0f;
    const float anchor_x = state->position.x;
    const float anchor_y = state->position.y;
    const float anchor_z = state->position.z + 1.4f;
    const float desired_x = anchor_x - std::sin(state->yaw) * behind;
    const float desired_y = anchor_y - std::cos(state->yaw) * behind;
    const float desired_z = state->position.z + 4.2f;
    float camera_fraction = 1.0f;
    world::WorldContactHit camera_hit{};
    if (world_scene.runtime().segment_contact(
            anchor_x, anchor_y, anchor_z, desired_x, desired_y, desired_z,
            &camera_hit)) {
        // Leave a small margin before the wall so the near plane cannot
        // expose geometry through the camera when the player is close to it.
        camera_fraction = std::fmax(0.15f, camera_hit.fraction - 0.04f);
    }
    camera.x = anchor_x + (desired_x - anchor_x) * camera_fraction;
    camera.y = anchor_y + (desired_y - anchor_y) * camera_fraction;
    camera.z = anchor_z + (desired_z - anchor_z) * camera_fraction;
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

render::WorldRenderStats DriveScreen::render(render::RenderBackend backend) {
    if (!open_) {
        return {};
    }
    clear_target();
    render::RasterTarget target{pixels_, depth_buffer, width_, height_, pitch_};
    const render::WorldCamera camera = make_camera();
    render::WorldRenderStats stats = drive_scene.render(target, camera, backend);
    const std::size_t player_drawn = render_player_vehicle(target, camera,
                                                            backend);
    stats.drawn_triangles += player_drawn;
    const std::size_t traffic_drawn = render_traffic(target, camera, backend);
    stats.drawn_triangles += traffic_drawn;
    const std::size_t event_barriers_drawn = render_event_barriers(
        target, camera, backend);
    stats.drawn_triangles += event_barriers_drawn;
    const std::size_t rival_drawn = render_rival(target, camera, backend);
    stats.drawn_triangles += rival_drawn;
    std::size_t rival_grid_drawn = 0u;
    for (std::size_t index = 1u; index < race_opponent_grid_runtime.count();
         ++index) {
        const drive::RaceOpponentRuntime* rival =
            race_opponent_grid_runtime.opponent(index);
        if (rival != nullptr && rival->active()) {
            rival_grid_drawn += render_rival(target, camera, backend,
                                             &rival->state());
        }
    }
    stats.drawn_triangles += rival_grid_drawn;
    const std::size_t police_drawn = render_police(target, camera, backend);
    stats.drawn_triangles += police_drawn;
    const drive::RaceRuntimeState* race = drive_scene.runtime().race_state();
    const DriveHudState hud_state{
        player(), race_route.loaded() ? &race_route : nullptr,
        race != nullptr ? race->route_distance : 0.0f,
        race != nullptr ? race->next_gate_index : 0u,
        telemetry_.simulation.traffic_count,
        telemetry_.simulation.status != drive::DriveFrameStatus::WorldUnavailable,
        race_opponent_runtime.state().route_distance,
        rival_active()};
    std::size_t rear_mirror_agents = 0;
    if (backend.submit_overlay != nullptr) {
        std::memset(hud_overlay_pixels, 0, sizeof(hud_overlay_pixels));
        render::RasterTarget overlay_target{
            hud_overlay_pixels, nullptr, width_, height_, width_};
        rear_mirror_agents = render_rear_mirror(overlay_target);
        render_drive_hud(overlay_target, hud_state);
        // Keep the first GPU smoke unmistakable even when the selected spawn
        // tile has no visible scenery in its near plane.
        const unsigned overlay_cx = width_ / 2u;
        const unsigned overlay_cy = height_ / 2u;
        if (overlay_cx < width_ && overlay_cy < height_) {
            hud_overlay_pixels[static_cast<std::size_t>(overlay_cy) * width_ +
                              overlay_cx] = 0xffffffffu;
        }
        backend.submit_overlay(backend.context, hud_overlay_pixels, width_,
                               height_, width_);
    } else {
        rear_mirror_agents = render_rear_mirror(target);
        render_drive_hud(target, hud_state);
    }
    ++telemetry_.frame_index;
    telemetry_.render = stats;
    telemetry_.resident_tiles = world_scene.runtime().stream().resident_count();
    telemetry_.resident_tile_bytes = world_scene.runtime().stream().resident_bytes();
    telemetry_.resident_textures = world_scene.textures().resident_count();
    telemetry_.resident_texture_bytes = world_scene.textures().resident_bytes();
    telemetry_.texture_hits = world_scene.textures().lookup_hits();
    telemetry_.texture_misses = world_scene.textures().lookup_misses();
    telemetry_.player_drawn_triangles = player_drawn;
    telemetry_.traffic_drawn_triangles = traffic_drawn;
    telemetry_.event_barrier_drawn_triangles = event_barriers_drawn;
    telemetry_.rival_drawn_triangles = rival_drawn + rival_grid_drawn;
    telemetry_.rival_progress = race_opponent_runtime.state().route_distance;
    telemetry_.rival_speed = race_opponent_runtime.state().vehicle.speed;
    telemetry_.rival_lap = race_opponent_runtime.state().lap;
    telemetry_.rival_recoveries = race_opponent_runtime.state().recoveries;
    telemetry_.rival_count = race_opponent_grid_runtime.count();
    telemetry_.rival_active_count = race_opponent_grid_runtime.active_count();
    telemetry_.rival_status = race_opponent_runtime.state().status;
    telemetry_.opponent_vehicle_loaded = opponent_vehicle_model.loaded();
    telemetry_.opponent_vehicle_triangles = opponent_vehicle_model.triangle_count();
    telemetry_.police_vehicle_loaded = police_vehicle_model.loaded();
    telemetry_.police_vehicle_triangles = police_vehicle_model.triangle_count();
    telemetry_.police_drawn_triangles = police_drawn;
    telemetry_.pursuit_units = pursuit_runtime.active_count();
    telemetry_.pursuit_heat = pursuit_runtime.state().heat;
    telemetry_.pursuit_status = pursuit_runtime.state().status;
    telemetry_.rear_mirror_agents = rear_mirror_agents;
    if (telemetry_.frame_index % 60u == 0u) {
        platform::log(
            "[nfsmw-drive] frame=%u tiles=%u tile_bytes=%u input=%u "
            "queued=%u drawn=%u traffic=%u traffic_drawn=%u police=%u "
            "race=%.1f "
            "gate=%u textures=%u/%u\n",
            static_cast<unsigned>(telemetry_.frame_index),
            static_cast<unsigned>(telemetry_.resident_tiles),
            static_cast<unsigned>(telemetry_.resident_tile_bytes),
            static_cast<unsigned>(stats.input_triangles),
            static_cast<unsigned>(stats.queued_triangles),
            static_cast<unsigned>(stats.drawn_triangles),
            static_cast<unsigned>(telemetry_.simulation.traffic_count),
            static_cast<unsigned>(telemetry_.traffic_drawn_triangles),
            static_cast<unsigned>(telemetry_.police_drawn_triangles),
            telemetry_.race_distance,
            static_cast<unsigned>(telemetry_.race_gate),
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

std::size_t DriveScreen::render_rear_mirror(
    render::RasterTarget target) const {
    const drive::VehicleState* state = player();
    if (state == nullptr || target.pixels == nullptr || target.width < 360 ||
        target.height < 200 || target.pitch < target.width) {
        return 0;
    }
    const int mirror_width = target.width >= 640 ? 320 :
                             static_cast<int>(target.width) / 2;
    const int mirror_height = target.height >= 260 ? 104 : 80;
    const int mirror_left = (static_cast<int>(target.width) - mirror_width) / 2;
    const int mirror_top = 80;
    if (mirror_left < 0 || mirror_top + mirror_height >=
            static_cast<int>(target.height)) {
        return 0;
    }
    const int inner_left = mirror_left + 4;
    const int inner_top = mirror_top + 4;
    const int inner_width = mirror_width - 8;
    const int inner_height = mirror_height - 8;
    overlay_rect(target, mirror_left, mirror_top, mirror_width, mirror_height,
                 0xff080a0cu);
    overlay_rect(target, inner_left, inner_top, inner_width, inner_height,
                 0xff25313au);
    // A restrained horizon and center mark make the reverse direction clear
    // even when no NPC is currently inside the rear frustum.
    overlay_rect(target, inner_left, inner_top + inner_height / 2,
                 inner_width, 1, 0xff53636cu);
    overlay_rect(target, mirror_left + mirror_width / 2, inner_top + 8, 1,
                 inner_height - 16, 0xff4b5a60u);

    const float sine = std::sin(state->yaw);
    const float cosine = std::cos(state->yaw);
    const float center_x = static_cast<float>(mirror_left + mirror_width / 2);
    const float center_y = static_cast<float>(inner_top + inner_height * 0.55f);
    const float projection_scale = static_cast<float>(inner_width) * 0.42f;
    std::size_t drawn = 0;
    for (unsigned index = 0; index < kTrafficAgentCapacity; ++index) {
        const drive::TrafficAgent* agent = traffic_simulation.agent(index);
        if (agent == nullptr || !agent->active) {
            continue;
        }
        const float dx = agent->vehicle.position.x - state->position.x;
        const float dy = agent->vehicle.position.y - state->position.y;
        const float rear_distance = -(dx * sine + dy * cosine);
        const float lateral = dx * cosine - dy * sine;
        if (!std::isfinite(rear_distance) || !std::isfinite(lateral) ||
            rear_distance < 0.75f || rear_distance > 55.0f ||
            std::fabs(lateral) > rear_distance * 1.35f) {
            continue;
        }
        const float projected_x = center_x + lateral * projection_scale /
                                  rear_distance;
        const float projected_y = center_y -
            (agent->vehicle.position.z - state->position.z) *
                projection_scale * 0.5f / rear_distance;
        const int car_width = static_cast<int>(
            std::fmax(5.0f, std::fmin(26.0f, projection_scale * 0.16f /
                                      rear_distance)));
        const int car_height = static_cast<int>(
            std::fmax(3.0f, std::fmin(16.0f, car_width * 0.58f)));
        const int car_left = static_cast<int>(projected_x) - car_width / 2;
        const int car_top = static_cast<int>(projected_y) - car_height / 2;
        const std::uint32_t body = (agent->model & 1u) != 0u
            ? 0xffa77b45u : 0xffaeb9c0u;
        overlay_rect(target, car_left, car_top, car_width, car_height, body);
        if (car_width >= 8) {
            overlay_rect(target, car_left + car_width / 5, car_top + 1,
                         car_width * 3 / 5, car_height / 3,
                         0xff39434au);
        }
        if (agent->vehicle.braking > 0.5f && car_width >= 6) {
            overlay_rect(target, car_left + 1, car_top + car_height - 2, 2, 2,
                         0xff2020ffu);
            overlay_rect(target, car_left + car_width - 3,
                         car_top + car_height - 2, 2, 2, 0xff2020ffu);
        }
        ++drawn;
    }
    return drawn;
}

std::size_t DriveScreen::render_player_vehicle(
    render::RasterTarget target, const render::WorldCamera& camera,
    render::RenderBackend backend) {
    const drive::VehicleState* state = player();
    if (state == nullptr || !player_vehicle_model.loaded()) {
        return 0;
    }
    // Keep the player model independent from the world budget. This prefix
    // contains the body plus a readable set of faces from all four wheels.
    constexpr std::size_t kMaxTriangles = 256;
    constexpr std::size_t kBodyTriangles = 192;
    constexpr std::size_t kWheelTriangles = 12;
    render::RenderPrimitive batch[kMaxTriangles]{};
    std::size_t batch_count = 0;
    std::size_t selected[kMaxTriangles]{};
    std::size_t selected_count = 0;
    const std::size_t model_count = player_vehicle_model.triangle_count();
    for (std::size_t triangle_index = 0;
         triangle_index < model_count && selected_count < kBodyTriangles;
         ++triangle_index) {
        if (player_vehicle_model.part(triangle_index) == 0u) {
            selected[selected_count++] = triangle_index;
        }
    }
    for (unsigned wheel = 1; wheel <= 4u; ++wheel) {
        std::size_t wheel_count = 0;
        for (std::size_t triangle_index = 0;
             triangle_index < model_count && selected_count < kMaxTriangles &&
             wheel_count < kWheelTriangles; ++triangle_index) {
            if (player_vehicle_model.part(triangle_index) == wheel) {
                selected[selected_count++] = triangle_index;
                ++wheel_count;
            }
        }
    }
    const float forward_x = std::sin(state->yaw);
    const float forward_y = std::cos(state->yaw);
    const float side_x = forward_y;
    const float side_y = -forward_x;
    const float steering = std::fmax(-0.55f,
        std::fmin(0.55f, state->wheel_steer * 0.55f));
    const float wheel_cos = std::cos(player_wheel_angle_);
    const float wheel_sin = std::sin(player_wheel_angle_);
    for (std::size_t selected_index = 0;
         selected_index < selected_count; ++selected_index) {
        const std::size_t triangle_index = selected[selected_index];
        const drive::TrafficVehicleTriangle& triangle =
            player_vehicle_model.triangles()[triangle_index];
        render::RenderPrimitive primitive{};
        primitive.texture = {player_vehicle_model.atlas_pixels(),
                             player_vehicle_model.atlas_width(),
                             player_vehicle_model.atlas_height()};
        primitive.color = triangle.color;
        primitive.material = 0x6f00u;
        primitive.pass = render::RenderPass::Opaque;
        const unsigned part = player_vehicle_model.part(triangle_index);
        const float* pivot = part >= 1u && part <= 4u
            ? player_vehicle_model.metadata().wheel_pivots +
                (part - 1u) * 3u : nullptr;
        bool visible = true;
        float depth = 0.0f;
        for (unsigned vertex = 0; vertex < 3u; ++vertex) {
            float local_x = triangle.position[vertex * 3u];
            float local_y = triangle.position[vertex * 3u + 1u];
            float local_z = triangle.position[vertex * 3u + 2u];
            if (pivot != nullptr) {
                const float relative_y = local_y - pivot[1];
                const float relative_z = local_z - pivot[2];
                const float rolled_y = relative_y * wheel_cos -
                                       relative_z * wheel_sin;
                local_z = pivot[2] + relative_y * wheel_sin +
                          relative_z * wheel_cos;
                local_y = pivot[1] + rolled_y;
                if (part <= 2u) {
                    const float relative_x = local_x - pivot[0];
                    const float steered_x = relative_x * std::cos(steering) +
                                            rolled_y * std::sin(steering);
                    local_y = pivot[1] - relative_x * std::sin(steering) +
                              rolled_y * std::cos(steering);
                    local_x = pivot[0] + steered_x;
                }
            }
            const float world[3] = {
                state->position.x + forward_x * local_x + side_x * local_y,
                state->position.y + forward_y * local_x + side_y * local_y,
                state->position.z + local_z};
            visible = visible && project_world_point(
                camera, world, primitive.vertices[vertex]);
            primitive.vertices[vertex].u = triangle.uv[vertex * 2u];
            primitive.vertices[vertex].v = triangle.uv[vertex * 2u + 1u];
            depth += primitive.vertices[vertex].depth;
        }
        if (visible && std::isfinite(depth)) {
            primitive.depth = depth / 3.0f;
            batch[batch_count++] = primitive;
        }
    }
    if (state->braking > 0.5f && batch_count + 4u <= kMaxTriangles) {
        const float local[4][3] = {
            {-1.52f, -0.65f, 0.40f}, {-1.52f, -0.39f, 0.40f},
            {-1.52f, -0.39f, 0.58f}, {-1.52f, -0.65f, 0.58f}};
        const unsigned triangle_indices[2][3] = {
            {0u, 1u, 2u}, {0u, 2u, 3u}};
        for (int lamp_side : {-1, 1}) {
            for (const auto& indices : triangle_indices) {
                render::RenderPrimitive lamp{};
                lamp.color = 0xff2020ffu;
                lamp.material = lamp_side > 0 ? 0x6f11u : 0x6f10u;
                lamp.pass = render::RenderPass::Opaque;
                bool visible = true;
                float depth = 0.0f;
                for (unsigned vertex = 0; vertex < 3u; ++vertex) {
                    const float side = static_cast<float>(lamp_side);
                    const float local_x = local[indices[vertex]][0];
                    const float local_y = side > 0.0f
                        ? -local[indices[vertex]][1]
                        : local[indices[vertex]][1];
                    const float world[3] = {
                        state->position.x + forward_x * local_x +
                            side_x * local_y,
                        state->position.y + forward_y * local_x +
                            side_y * local_y,
                        state->position.z + local[indices[vertex]][2]};
                    visible = visible && project_world_point(
                        camera, world, lamp.vertices[vertex]);
                    depth += lamp.vertices[vertex].depth;
                }
                if (visible && std::isfinite(depth)) {
                    lamp.depth = depth / 3.0f;
                    batch[batch_count++] = lamp;
                }
            }
        }
    }
    if (backend.submit_batch != nullptr && batch_count != 0) {
        const std::size_t submitted = backend.submit_batch(
            backend.context, batch, batch_count);
        return submitted > batch_count ? batch_count : submitted;
    }
    std::size_t drawn = 0;
    for (std::size_t index = 0; index < batch_count; ++index) {
        const render::RenderPrimitive& primitive = batch[index];
        const bool touched = backend.submit != nullptr
            ? backend.submit(backend.context, primitive)
            : render::rasterize_triangle(target, primitive.vertices,
                                         primitive.color, primitive.texture);
        if (touched) {
            ++drawn;
        }
    }
    return drawn;
}

std::size_t DriveScreen::render_event_barriers(
    render::RasterTarget target, const render::WorldCamera& camera,
    render::RenderBackend backend) {
    if (!event_barrier_runtime_.bound()) {
        return 0;
    }
    // Roadblock markers are deliberately tiny and bounded. They make the
    // recovered event references visible while the original world-instance
    // converter is still being implemented, and can be replaced without
    // changing the event catalog or route readers.
    render::RenderPrimitive batch[drive::kEventBarrierCapacity * 2u]{};
    std::size_t batch_count = 0;
    for (std::size_t index = 0;
         index < event_barrier_runtime_.count() &&
         batch_count + 1u < drive::kEventBarrierCapacity * 2u; ++index) {
        const drive::EventBarrierMarker* marker =
            event_barrier_runtime_.marker(index);
        if (marker == nullptr || !marker->active) {
            continue;
        }
        const float forward_x = std::sin(marker->yaw);
        const float forward_y = std::cos(marker->yaw);
        const float side_x = forward_y;
        const float side_y = -forward_x;
        constexpr float half_width = 2.4f;
        constexpr float bottom_offset = 0.05f;
        constexpr float height = 0.85f;
        const float cx = marker->position.x;
        const float cy = marker->position.y;
        const float bottom = marker->position.z + bottom_offset;
        const float top = bottom + height;
        const float world[4][3] = {
            {cx - side_x * half_width, cy - side_y * half_width, bottom},
            {cx + side_x * half_width, cy + side_y * half_width, bottom},
            {cx + side_x * half_width, cy + side_y * half_width, top},
            {cx - side_x * half_width, cy - side_y * half_width, top},
        };
        render::ScreenVertex projected[4]{};
        bool visible = true;
        for (unsigned vertex = 0; vertex < 4u; ++vertex) {
            visible = visible && project_world_point(
                camera, world[vertex], projected[vertex]);
        }
        if (!visible) {
            continue;
        }
        const std::uint32_t color = (index & 1u) == 0u
            ? 0xffd5272fu : 0xfff2d34fu;
        const render::ScreenVertex triangles[2][3] = {
            {projected[0], projected[1], projected[2]},
            {projected[0], projected[2], projected[3]},
        };
        for (const auto& vertices : triangles) {
            render::RenderPrimitive& primitive = batch[batch_count++];
            primitive.vertices[0] = vertices[0];
            primitive.vertices[1] = vertices[1];
            primitive.vertices[2] = vertices[2];
            primitive.color = color;
            primitive.material = 0x9300u;
            primitive.pass = render::RenderPass::Opaque;
            primitive.depth = (vertices[0].depth + vertices[1].depth +
                               vertices[2].depth) / 3.0f;
        }
    }
    if (batch_count == 0u) {
        return 0;
    }
    if (backend.submit_batch != nullptr) {
        const std::size_t submitted = backend.submit_batch(
            backend.context, batch, batch_count);
        return submitted > batch_count ? batch_count : submitted;
    }
    std::size_t drawn = 0;
    for (std::size_t index = 0; index < batch_count; ++index) {
        const render::RenderPrimitive& primitive = batch[index];
        const bool touched = backend.submit != nullptr
            ? backend.submit(backend.context, primitive)
            : render::rasterize_triangle(target, primitive.vertices,
                                         primitive.color);
        if (touched) {
            ++drawn;
        }
    }
    return drawn;
}

std::size_t DriveScreen::render_rival(
    render::RasterTarget target, const render::WorldCamera& camera,
    render::RenderBackend backend, const drive::RaceOpponentState* override_state) {
    if (override_state == nullptr &&
        (!rival_started_ || !race_opponent_runtime.active())) {
        return 0;
    }
    if (override_state != nullptr &&
        override_state->status != drive::RaceOpponentStatus::Running) {
        return 0;
    }
    const drive::RaceOpponentState& state = override_state != nullptr
        ? *override_state : race_opponent_runtime.state();
    if (opponent_vehicle_model.loaded()) {
        constexpr std::size_t kMaxTriangles = 256;
        constexpr std::size_t kBodyTriangles = 192;
        constexpr std::size_t kWheelTriangles = 12;
        render::RenderPrimitive batch[kMaxTriangles]{};
        std::size_t selected[kMaxTriangles]{};
        std::size_t selected_count = 0;
        const std::size_t model_count = opponent_vehicle_model.triangle_count();
        for (std::size_t triangle_index = 0;
             triangle_index < model_count && selected_count < kBodyTriangles;
             ++triangle_index) {
            if (opponent_vehicle_model.part(triangle_index) == 0u) {
                selected[selected_count++] = triangle_index;
            }
        }
        for (unsigned wheel = 1; wheel <= 4u; ++wheel) {
            std::size_t wheel_count = 0;
            for (std::size_t triangle_index = 0;
                 triangle_index < model_count && selected_count < kMaxTriangles &&
                 wheel_count < kWheelTriangles; ++triangle_index) {
                if (opponent_vehicle_model.part(triangle_index) == wheel) {
                    selected[selected_count++] = triangle_index;
                    ++wheel_count;
                }
            }
        }
        const float forward_x = std::sin(state.vehicle.yaw);
        const float forward_y = std::cos(state.vehicle.yaw);
        const float side_x = forward_y;
        const float side_y = -forward_x;
        const float wheel_cos = std::cos(rival_wheel_angle_);
        const float wheel_sin = std::sin(rival_wheel_angle_);
        std::size_t batch_count = 0;
        for (std::size_t selected_index = 0;
             selected_index < selected_count; ++selected_index) {
            const std::size_t triangle_index = selected[selected_index];
            const drive::TrafficVehicleTriangle& triangle =
                opponent_vehicle_model.triangles()[triangle_index];
            render::RenderPrimitive primitive{};
            primitive.texture = {opponent_vehicle_model.atlas_pixels(),
                                 opponent_vehicle_model.atlas_width(),
                                 opponent_vehicle_model.atlas_height()};
            primitive.color = triangle.color;
            primitive.material = 0x7f00u;
            primitive.pass = render::RenderPass::Opaque;
            const unsigned part = opponent_vehicle_model.part(triangle_index);
            const float* pivot = part >= 1u && part <= 4u
                ? opponent_vehicle_model.metadata().wheel_pivots +
                    (part - 1u) * 3u : nullptr;
            bool visible = true;
            float depth = 0.0f;
            for (unsigned vertex = 0; vertex < 3u; ++vertex) {
                float local_x = triangle.position[vertex * 3u];
                float local_y = triangle.position[vertex * 3u + 1u];
                float local_z = triangle.position[vertex * 3u + 2u];
                if (pivot != nullptr) {
                    const float relative_y = local_y - pivot[1];
                    const float relative_z = local_z - pivot[2];
                    const float rolled_y = relative_y * wheel_cos -
                                           relative_z * wheel_sin;
                    local_z = pivot[2] + relative_y * wheel_sin +
                              relative_z * wheel_cos;
                    local_y = pivot[1] + rolled_y;
                }
                const float world[3] = {
                    state.vehicle.position.x + forward_x * local_x +
                        side_x * local_y,
                    state.vehicle.position.y + forward_y * local_x +
                        side_y * local_y,
                    state.vehicle.position.z + local_z};
                visible = visible && project_world_point(
                    camera, world, primitive.vertices[vertex]);
                primitive.vertices[vertex].u = triangle.uv[vertex * 2u];
                primitive.vertices[vertex].v = triangle.uv[vertex * 2u + 1u];
                depth += primitive.vertices[vertex].depth;
            }
            if (visible && std::isfinite(depth) && batch_count < kMaxTriangles) {
                primitive.depth = depth / 3.0f;
                batch[batch_count++] = primitive;
            }
        }
        if (backend.submit_batch != nullptr && batch_count != 0u) {
            const std::size_t submitted = backend.submit_batch(
                backend.context, batch, batch_count);
            return submitted > batch_count ? batch_count : submitted;
        }
        std::size_t drawn = 0;
        for (std::size_t index = 0; index < batch_count; ++index) {
            const render::RenderPrimitive& primitive = batch[index];
            const bool touched = backend.submit != nullptr
                ? backend.submit(backend.context, primitive)
                : render::rasterize_triangle(target, primitive.vertices,
                                              primitive.color,
                                              primitive.texture);
            if (touched) ++drawn;
        }
        return drawn;
    }
    const float forward_x = std::sin(state.vehicle.yaw);
    const float forward_y = std::cos(state.vehicle.yaw);
    const float side_x = forward_y;
    const float side_y = -forward_x;
    constexpr float half_width = 0.78f;
    constexpr float half_length = 1.85f;
    constexpr float body_height = 0.48f;
    const float cx = state.vehicle.position.x;
    const float cy = state.vehicle.position.y;
    const float cz = state.vehicle.position.z + body_height;
    const float points[4][3] = {
        {cx + forward_x * half_length + side_x * half_width,
         cy + forward_y * half_length + side_y * half_width, cz},
        {cx + forward_x * half_length - side_x * half_width,
         cy + forward_y * half_length - side_y * half_width, cz},
        {cx - forward_x * half_length - side_x * half_width,
         cy - forward_y * half_length - side_y * half_width, cz},
        {cx - forward_x * half_length + side_x * half_width,
         cy - forward_y * half_length + side_y * half_width, cz},
    };
    render::ScreenVertex projected[4]{};
    bool visible = true;
    for (unsigned vertex = 0; vertex < 4u; ++vertex) {
        visible = visible && project_world_point(
            camera, points[vertex], projected[vertex]);
    }
    if (!visible) return 0;
    render::RenderPrimitive batch[3]{};
    const render::ScreenVertex body_a[3] = {
        projected[0], projected[1], projected[2]};
    const render::ScreenVertex body_b[3] = {
        projected[0], projected[2], projected[3]};
    batch[0].vertices[0] = body_a[0];
    batch[0].vertices[1] = body_a[1];
    batch[0].vertices[2] = body_a[2];
    batch[0].color = 0xffa81f2au;
    batch[0].material = 0x8f00u;
    batch[0].depth = (body_a[0].depth + body_a[1].depth +
                      body_a[2].depth) / 3.0f;
    batch[1].vertices[0] = body_b[0];
    batch[1].vertices[1] = body_b[1];
    batch[1].vertices[2] = body_b[2];
    batch[1].color = 0xff7d1721u;
    batch[1].material = 0x8f01u;
    batch[1].depth = (body_b[0].depth + body_b[1].depth +
                      body_b[2].depth) / 3.0f;
    const float roof_z = state.vehicle.position.z + 1.02f;
    const float roof_half = 0.22f;
    const float roof_points[4][3] = {
        {cx + side_x * roof_half, cy + side_y * roof_half, roof_z},
        {cx - side_x * roof_half, cy - side_y * roof_half, roof_z},
        {cx - side_x * roof_half + forward_x * 0.42f,
         cy - side_y * roof_half + forward_y * 0.42f, roof_z},
        {cx + side_x * roof_half + forward_x * 0.42f,
         cy + side_y * roof_half + forward_y * 0.42f, roof_z},
    };
    render::ScreenVertex roof[4]{};
    bool roof_visible = true;
    for (unsigned vertex = 0; vertex < 4u; ++vertex) {
        roof_visible = roof_visible && project_world_point(
            camera, roof_points[vertex], roof[vertex]);
    }
    std::size_t batch_count = 2;
    if (roof_visible) {
        batch[2].vertices[0] = roof[0];
        batch[2].vertices[1] = roof[1];
        batch[2].vertices[2] = roof[2];
        batch[2].color = 0xfff2d34fu;
        batch[2].material = 0x8f10u;
        batch[2].depth = (roof[0].depth + roof[1].depth +
                          roof[2].depth) / 3.0f;
        batch_count = 3;
    }
    std::size_t drawn = 0;
    if (backend.submit_batch != nullptr) {
        const std::size_t submitted = backend.submit_batch(
            backend.context, batch, batch_count);
        drawn = submitted > batch_count ? batch_count : submitted;
    } else {
        for (std::size_t index = 0; index < batch_count; ++index) {
            const render::RenderPrimitive& primitive = batch[index];
            const bool touched = backend.submit != nullptr
                ? backend.submit(backend.context, primitive)
                : render::rasterize_triangle(
                    target, primitive.vertices, primitive.color);
            if (touched) ++drawn;
        }
    }
    return drawn;
}

std::size_t DriveScreen::render_police(
    render::RasterTarget target, const render::WorldCamera& camera,
    render::RenderBackend backend) {
    if (!pursuit_started_ || pursuit_runtime.active_count() == 0u) {
        return 0;
    }
    if (police_vehicle_model.loaded()) {
        constexpr std::size_t kMaxTriangles = 256;
        constexpr std::size_t kBodyTriangles = 192;
        constexpr std::size_t kLightTriangles = 32;
        constexpr std::size_t kWheelTriangles = 8;
        std::size_t drawn = 0;
        for (unsigned index = 0; index < kPoliceUnitCapacity; ++index) {
            const drive::PoliceUnit* unit = pursuit_runtime.unit(index);
            if (unit == nullptr) {
                continue;
            }
            std::size_t selected[kMaxTriangles]{};
            std::size_t selected_count = 0;
            const std::size_t model_count = police_vehicle_model.triangle_count();
            for (std::size_t triangle_index = 0;
                 triangle_index < model_count &&
                 selected_count < kBodyTriangles; ++triangle_index) {
                if (police_vehicle_model.part(triangle_index) == 0u) {
                    selected[selected_count++] = triangle_index;
                }
            }
            std::size_t light_count = 0;
            for (std::size_t triangle_index = 0;
                 triangle_index < model_count &&
                 selected_count < kBodyTriangles + kLightTriangles &&
                 light_count < kLightTriangles; ++triangle_index) {
                if (police_vehicle_model.part(triangle_index) == 5u) {
                    selected[selected_count++] = triangle_index;
                    ++light_count;
                }
            }
            for (unsigned wheel = 1; wheel <= 4u; ++wheel) {
                std::size_t wheel_count = 0;
                for (std::size_t triangle_index = 0;
                     triangle_index < model_count &&
                     selected_count < kMaxTriangles &&
                     wheel_count < kWheelTriangles; ++triangle_index) {
                    if (police_vehicle_model.part(triangle_index) == wheel) {
                        selected[selected_count++] = triangle_index;
                        ++wheel_count;
                    }
                }
            }
            const float forward_x = std::sin(unit->vehicle.yaw);
            const float forward_y = std::cos(unit->vehicle.yaw);
            const float side_x = forward_y;
            const float side_y = -forward_x;
            const float wheel_cos = std::cos(police_wheel_angles_[index]);
            const float wheel_sin = std::sin(police_wheel_angles_[index]);
            render::RenderPrimitive batch[kMaxTriangles]{};
            std::size_t batch_count = 0;
            for (std::size_t selected_index = 0;
                 selected_index < selected_count && batch_count < kMaxTriangles;
                 ++selected_index) {
                const std::size_t triangle_index = selected[selected_index];
                const drive::TrafficVehicleTriangle& triangle =
                    police_vehicle_model.triangles()[triangle_index];
                render::RenderPrimitive primitive{};
                primitive.texture = {police_vehicle_model.atlas_pixels(),
                                     police_vehicle_model.atlas_width(),
                                     police_vehicle_model.atlas_height()};
                primitive.color = triangle.color;
                primitive.material = 0x8d00u;
                primitive.pass = render::RenderPass::Opaque;
                const unsigned part = police_vehicle_model.part(triangle_index);
                const float* pivot = part >= 1u && part <= 4u
                    ? police_vehicle_model.metadata().wheel_pivots +
                        (part - 1u) * 3u : nullptr;
                bool visible = true;
                float depth = 0.0f;
                for (unsigned vertex = 0; vertex < 3u; ++vertex) {
                    float local_x = triangle.position[vertex * 3u];
                    float local_y = triangle.position[vertex * 3u + 1u];
                    float local_z = triangle.position[vertex * 3u + 2u];
                    if (pivot != nullptr) {
                        const float relative_y = local_y - pivot[1];
                        const float relative_z = local_z - pivot[2];
                        const float rolled_y = relative_y * wheel_cos -
                                               relative_z * wheel_sin;
                        local_z = pivot[2] + relative_y * wheel_sin +
                                  relative_z * wheel_cos;
                        local_y = pivot[1] + rolled_y;
                    }
                    const float world[3] = {
                        unit->vehicle.position.x + forward_x * local_x +
                            side_x * local_y,
                        unit->vehicle.position.y + forward_y * local_x +
                            side_y * local_y,
                        unit->vehicle.position.z + local_z};
                    visible = visible && project_world_point(
                        camera, world, primitive.vertices[vertex]);
                    primitive.vertices[vertex].u = triangle.uv[vertex * 2u];
                    primitive.vertices[vertex].v = triangle.uv[vertex * 2u + 1u];
                    depth += primitive.vertices[vertex].depth;
                }
                if (visible && std::isfinite(depth)) {
                    primitive.depth = depth / 3.0f;
                    batch[batch_count++] = primitive;
                }
            }
            if (backend.submit_batch != nullptr && batch_count != 0u) {
                const std::size_t submitted = backend.submit_batch(
                    backend.context, batch, batch_count);
                drawn += submitted > batch_count ? batch_count : submitted;
            } else {
                for (std::size_t primitive_index = 0;
                     primitive_index < batch_count; ++primitive_index) {
                    const render::RenderPrimitive& primitive =
                        batch[primitive_index];
                    const bool touched = backend.submit != nullptr
                        ? backend.submit(backend.context, primitive)
                        : render::rasterize_triangle(
                            target, primitive.vertices, primitive.color,
                            primitive.texture);
                    if (touched) {
                        ++drawn;
                    }
                }
            }
        }
        return drawn;
    }
    std::size_t drawn = 0;
    for (unsigned index = 0; index < kPoliceUnitCapacity; ++index) {
        const drive::PoliceUnit* unit = pursuit_runtime.unit(index);
        if (unit == nullptr) continue;
        const float forward_x = std::sin(unit->vehicle.yaw);
        const float forward_y = std::cos(unit->vehicle.yaw);
        const float side_x = forward_y;
        const float side_y = -forward_x;
        constexpr float half_width = 0.78f;
        constexpr float half_length = 1.85f;
        constexpr float body_height = 0.48f;
        const float cx = unit->vehicle.position.x;
        const float cy = unit->vehicle.position.y;
        const float cz = unit->vehicle.position.z + body_height;
        const float points[4][3] = {
            {cx + forward_x * half_length + side_x * half_width,
             cy + forward_y * half_length + side_y * half_width, cz},
            {cx + forward_x * half_length - side_x * half_width,
             cy + forward_y * half_length - side_y * half_width, cz},
            {cx - forward_x * half_length - side_x * half_width,
             cy - forward_y * half_length - side_y * half_width, cz},
            {cx - forward_x * half_length + side_x * half_width,
             cy - forward_y * half_length + side_y * half_width, cz},
        };
        render::ScreenVertex projected[4]{};
        bool visible = true;
        for (unsigned vertex = 0; vertex < 4u; ++vertex) {
            visible = visible && project_world_point(
                camera, points[vertex], projected[vertex]);
        }
        if (!visible) continue;
        render::RenderPrimitive batch[4]{};
        const render::ScreenVertex body_triangles[2][3] = {
            {projected[0], projected[1], projected[2]},
            {projected[0], projected[2], projected[3]},
        };
        std::size_t batch_count = 0;
        for (const auto& vertices : body_triangles) {
            render::RenderPrimitive primitive{};
            primitive.vertices[0] = vertices[0];
            primitive.vertices[1] = vertices[1];
            primitive.vertices[2] = vertices[2];
            primitive.color = 0xff202c58u;
            primitive.material = 0x8e00u;
            primitive.depth = (vertices[0].depth + vertices[1].depth +
                               vertices[2].depth) / 3.0f;
            batch[batch_count++] = primitive;
        }
        const float roof_z = unit->vehicle.position.z + 1.02f;
        const float roof_center_x = unit->vehicle.position.x;
        const float roof_center_y = unit->vehicle.position.y;
        const float roof_half = 0.22f;
        const float roof_points[4][3] = {
            {roof_center_x + side_x * roof_half,
             roof_center_y + side_y * roof_half, roof_z},
            {roof_center_x - side_x * roof_half,
             roof_center_y - side_y * roof_half, roof_z},
            {roof_center_x - side_x * roof_half + forward_x * 0.42f,
             roof_center_y - side_y * roof_half + forward_y * 0.42f, roof_z},
            {roof_center_x + side_x * roof_half + forward_x * 0.42f,
             roof_center_y + side_y * roof_half + forward_y * 0.42f, roof_z},
        };
        render::ScreenVertex roof[4]{};
        bool roof_visible = true;
        for (unsigned vertex = 0; vertex < 4u; ++vertex) {
            roof_visible = roof_visible && project_world_point(
                camera, roof_points[vertex], roof[vertex]);
        }
        if (roof_visible) {
            const render::ScreenVertex lamp_a[3] = {roof[0], roof[1], roof[2]};
            const render::ScreenVertex lamp_b[3] = {roof[0], roof[2], roof[3]};
            batch[batch_count].vertices[0] = lamp_a[0];
            batch[batch_count].vertices[1] = lamp_a[1];
            batch[batch_count].vertices[2] = lamp_a[2];
            batch[batch_count].color = 0xff2030f0u;
            batch[batch_count].material = 0x8e10u;
            batch[batch_count].depth = (lamp_a[0].depth + lamp_a[1].depth +
                                        lamp_a[2].depth) / 3.0f;
            ++batch_count;
            batch[batch_count].vertices[0] = lamp_b[0];
            batch[batch_count].vertices[1] = lamp_b[1];
            batch[batch_count].vertices[2] = lamp_b[2];
            batch[batch_count].color = 0xfff02020u;
            batch[batch_count].material = 0x8e11u;
            batch[batch_count].depth = (lamp_b[0].depth + lamp_b[1].depth +
                                        lamp_b[2].depth) / 3.0f;
            ++batch_count;
        }
        if (backend.submit_batch != nullptr) {
            const std::size_t submitted = backend.submit_batch(
                backend.context, batch, batch_count);
            drawn += submitted > batch_count ? batch_count : submitted;
        } else {
            for (std::size_t primitive_index = 0;
                 primitive_index < batch_count; ++primitive_index) {
                const render::RenderPrimitive& primitive =
                    batch[primitive_index];
                const bool touched = backend.submit != nullptr
                    ? backend.submit(backend.context, primitive)
                    : render::rasterize_triangle(
                        target, primitive.vertices, primitive.color);
                if (touched) ++drawn;
            }
        }
    }
    return drawn;
}

std::size_t DriveScreen::render_traffic(
    render::RasterTarget target, const render::WorldCamera& camera,
    render::RenderBackend backend) {
    if (!traffic_graph.loaded()) {
        return 0;
    }
    std::size_t drawn = 0;
    for (unsigned index = 0; index < kTrafficAgentCapacity; ++index) {
        const drive::TrafficAgent* agent = traffic_simulation.agent(index);
        if (agent == nullptr || !agent->active) {
            continue;
        }
        const std::size_t agent_drawn_before = drawn;
        const drive::TrafficVehiclePack& model = traffic_vehicle_models[
            agent->model % kTrafficVehicleModelCapacity];
        if (model.loaded()) {
            // Keep traffic bounded independently from the world triangle
            // budget. The first body/wheel records are enough for a readable
            // silhouette, while a GPU backend can raise this cap later.
            constexpr std::size_t kMaxModelTrianglesPerAgent = 100;
            constexpr std::size_t kBodyTrianglesPerAgent = 64;
            constexpr std::size_t kWheelTrianglesPerAgent = 8;
            render::RenderPrimitive batch[kMaxModelTrianglesPerAgent]{};
            std::size_t batch_count = 0;
            std::size_t selected[kMaxModelTrianglesPerAgent]{};
            std::size_t selected_count = 0;
            const std::size_t model_triangle_count = model.triangle_count();
            for (std::size_t triangle_index = 0;
                 triangle_index < model_triangle_count &&
                 selected_count < kBodyTrianglesPerAgent; ++triangle_index) {
                if (model.part(triangle_index) == 0u) {
                    selected[selected_count++] = triangle_index;
                }
            }
            for (unsigned wheel = 1; wheel <= 4u; ++wheel) {
                std::size_t wheel_count = 0;
                for (std::size_t triangle_index = 0;
                     triangle_index < model_triangle_count &&
                     selected_count < kMaxModelTrianglesPerAgent &&
                     wheel_count < kWheelTrianglesPerAgent; ++triangle_index) {
                    if (model.part(triangle_index) == wheel) {
                        selected[selected_count++] = triangle_index;
                        ++wheel_count;
                    }
                }
            }
            for (std::size_t triangle_index = 0;
                 triangle_index < model_triangle_count &&
                 selected_count < kMaxModelTrianglesPerAgent; ++triangle_index) {
                if (model.part(triangle_index) == 0u) {
                    continue;
                }
                selected[selected_count++] = triangle_index;
            }
            const float forward_x = std::sin(agent->vehicle.yaw);
            const float forward_y = std::cos(agent->vehicle.yaw);
            const float side_x = forward_y;
            const float side_y = -forward_x;
            for (std::size_t selected_index = 0;
                 selected_index < selected_count; ++selected_index) {
                const std::size_t triangle_index = selected[selected_index];
                const drive::TrafficVehicleTriangle& triangle =
                    model.triangles()[triangle_index];
                render::RenderPrimitive primitive{};
                primitive.texture = {model.atlas_pixels(), model.atlas_width(),
                                     model.atlas_height()};
                primitive.color = triangle.color;
                primitive.material = 0x7f00u + (agent->model %
                                                kTrafficVehicleModelCapacity);
                primitive.pass = render::RenderPass::Opaque;
                bool visible = true;
                float depth = 0.0f;
                const unsigned part = model.part(triangle_index);
                const float* pivot = part >= 1u && part <= 4u
                    ? model.metadata().wheel_pivots + (part - 1u) * 3u
                    : nullptr;
                const float wheel_angle = traffic_wheel_angles_[index];
                const float wheel_cos = std::cos(wheel_angle);
                const float wheel_sin = std::sin(wheel_angle);
                for (unsigned vertex = 0; vertex < 3; ++vertex) {
                    float local_x = triangle.position[vertex * 3u];
                    float local_y = triangle.position[vertex * 3u + 1u];
                    float local_z = triangle.position[vertex * 3u + 2u];
                    if (pivot != nullptr) {
                        const float relative_y = local_y - pivot[1];
                        const float relative_z = local_z - pivot[2];
                        local_y = pivot[1] + relative_y * wheel_cos -
                            relative_z * wheel_sin;
                        local_z = pivot[2] + relative_y * wheel_sin +
                            relative_z * wheel_cos;
                    }
                    float world[3] = {
                        agent->vehicle.position.x + forward_x * local_x +
                            side_x * local_y,
                        agent->vehicle.position.y + forward_y * local_x +
                            side_y * local_y,
                        agent->vehicle.position.z + local_z};
                    visible = visible && project_world_point(
                        camera, world, primitive.vertices[vertex]);
                    primitive.vertices[vertex].u = triangle.uv[vertex * 2u];
                    primitive.vertices[vertex].v = triangle.uv[vertex * 2u + 1u];
                    depth += primitive.vertices[vertex].depth;
                }
                if (!visible || !std::isfinite(depth)) {
                    continue;
                }
                primitive.depth = depth / 3.0f;
                batch[batch_count++] = primitive;
            }
            // The original traffic textures do not expose a stable brake-light
            // material across both models. Keep the effect backend-neutral by
            // drawing two small rear lamps from the same bounded primitive
            // batch whenever the NPC simulator is actually braking.
            if (agent->vehicle.braking > 0.5f &&
                batch_count + 4u <= kMaxModelTrianglesPerAgent) {
                const float lamp_x = -1.52f;
                const float lamp_z0 = 0.40f;
                const float lamp_z1 = 0.58f;
                const float lamp_half_width = 0.13f;
                for (int lamp_side : {-1, 1}) {
                    const float lamp_y = static_cast<float>(lamp_side) * 0.52f;
                    const float local[4][3] = {
                        {lamp_x, lamp_y - lamp_half_width, lamp_z0},
                        {lamp_x, lamp_y + lamp_half_width, lamp_z0},
                        {lamp_x, lamp_y + lamp_half_width, lamp_z1},
                        {lamp_x, lamp_y - lamp_half_width, lamp_z1}};
                    const unsigned triangle_indices[2][3] = {
                        {0u, 1u, 2u}, {0u, 2u, 3u}};
                    for (const auto& indices : triangle_indices) {
                        render::RenderPrimitive lamp{};
                        lamp.color = 0xff2020ffu;
                        lamp.material = 0x7f10u +
                            (agent->model % kTrafficVehicleModelCapacity);
                        lamp.pass = render::RenderPass::Opaque;
                        bool lamp_visible = true;
                        float lamp_depth = 0.0f;
                        for (unsigned vertex = 0; vertex < 3u; ++vertex) {
                            const float* point = local[indices[vertex]];
                            const float world[3] = {
                                agent->vehicle.position.x + forward_x * point[0] +
                                    side_x * point[1],
                                agent->vehicle.position.y + forward_y * point[0] +
                                    side_y * point[1],
                                agent->vehicle.position.z + point[2]};
                            lamp_visible = lamp_visible && project_world_point(
                                camera, world, lamp.vertices[vertex]);
                            lamp_depth += lamp.vertices[vertex].depth;
                        }
                        if (lamp_visible && std::isfinite(lamp_depth)) {
                            lamp.depth = lamp_depth / 3.0f;
                            batch[batch_count++] = lamp;
                        }
                    }
                }
            }
            if (backend.submit_batch != nullptr && batch_count != 0) {
                const std::size_t submitted = backend.submit_batch(
                    backend.context, batch, batch_count);
                drawn += submitted > batch_count ? batch_count : submitted;
            } else {
                for (std::size_t primitive_index = 0;
                     primitive_index < batch_count; ++primitive_index) {
                    const render::RenderPrimitive& primitive =
                        batch[primitive_index];
                    const bool touched = backend.submit != nullptr
                        ? backend.submit(backend.context, primitive)
                        : render::rasterize_triangle(
                            target, primitive.vertices, primitive.color,
                            primitive.texture);
                    if (touched) {
                        ++drawn;
                    }
                }
            }
            // A model can be outside the near/far range while its simulation
            // slot is still active. Fall through to the compact billboard in
            // that case so traffic never disappears solely because a mesh
            // LOD has no visible triangle for this camera.
            if (drawn != agent_drawn_before) {
                continue;
            }
        }
        const float forward_x = std::sin(agent->vehicle.yaw);
        const float forward_y = std::cos(agent->vehicle.yaw);
        const float side_x = forward_y;
        const float side_y = -forward_x;
        constexpr float half_width = 0.75f;
        constexpr float half_length = 1.8f;
        constexpr float body_height = 0.45f;
        const float cx = agent->vehicle.position.x;
        const float cy = agent->vehicle.position.y;
        const float cz = agent->vehicle.position.z + body_height;
        const float points[4][3] = {
            {cx + forward_x * half_length + side_x * half_width,
             cy + forward_y * half_length + side_y * half_width, cz},
            {cx + forward_x * half_length - side_x * half_width,
             cy + forward_y * half_length - side_y * half_width, cz},
            {cx - forward_x * half_length - side_x * half_width,
             cy - forward_y * half_length - side_y * half_width, cz},
            {cx - forward_x * half_length + side_x * half_width,
             cy - forward_y * half_length + side_y * half_width, cz},
        };
        render::ScreenVertex projected[4]{};
        bool visible = true;
        for (unsigned vertex = 0; vertex < 4; ++vertex) {
            visible = visible && project_world_point(
                camera, points[vertex], projected[vertex]);
        }
        if (!visible) {
            continue;
        }
        const std::uint32_t colors[] = {
            0xff3030e0u, 0xff30a030u, 0xffb03030u};
        const std::uint32_t color = colors[agent->model % 3u];
        const render::ScreenVertex triangles[2][3] = {
            {projected[0], projected[1], projected[2]},
            {projected[0], projected[2], projected[3]}};
        for (const auto& vertices : triangles) {
            render::RenderPrimitive primitive{};
            primitive.vertices[0] = vertices[0];
            primitive.vertices[1] = vertices[1];
            primitive.vertices[2] = vertices[2];
            primitive.color = color;
            primitive.material = 0;
            primitive.depth = (vertices[0].depth + vertices[1].depth +
                               vertices[2].depth) / 3.0f;
            if (backend.submit != nullptr) {
                if (backend.submit(backend.context, primitive)) {
                    ++drawn;
                }
            } else if (render::rasterize_triangle(
                           target, primitive.vertices, primitive.color)) {
                ++drawn;
            }
        }
    }
    return drawn;
}

} // namespace nfsmw::app
