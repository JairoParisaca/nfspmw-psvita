#include "nfsmw/world/world_runtime.hpp"

#include <cmath>

namespace nfsmw::world {

namespace {

bool sample_ground_triangle(const TilePackTriangle& triangle, float x, float y,
                            float previous_z, float& height, float& delta) {
    const float ax = triangle.position[0];
    const float ay = triangle.position[1];
    const float az = triangle.position[2];
    const float bx = triangle.position[3];
    const float by = triangle.position[4];
    const float bz = triangle.position[5];
    const float cx = triangle.position[6];
    const float cy = triangle.position[7];
    const float cz = triangle.position[8];
    const float determinant = (by - cy) * (ax - cx) +
                             (cx - bx) * (ay - cy);
    if (std::fabs(determinant) < 0.001f) {
        return false;
    }
    const float u = ((by - cy) * (x - cx) +
                     (cx - bx) * (y - cy)) / determinant;
    const float v = ((cy - ay) * (x - cx) +
                     (ax - cx) * (y - cy)) / determinant;
    if (u < -0.0001f || v < -0.0001f || u + v > 1.0001f) {
        return false;
    }
    height = u * az + v * bz + (1.0f - u - v) * cz;
    delta = std::fabs(height - previous_z);
    return std::isfinite(height) && std::isfinite(delta);
}

} // namespace

WorldRuntime::WorldRuntime(TileSlot* slots, std::size_t slot_capacity,
                           render::RenderPrimitive* queue_storage,
                           std::size_t queue_capacity,
                           WorldRuntimeConfig config)
    : slots_(slots), slot_capacity_(slot_capacity), reader_(),
      stream_(slots, slot_capacity, config.stream, load_tile_pack,
              unload_tile_pack, &reader_),
      renderer_(queue_storage, queue_capacity, config.render) {}

WorldRuntime::~WorldRuntime() { close(); }

void WorldRuntime::clear_ground_cache() const {
    for (GroundCacheEntry& entry : ground_cache_) {
        entry = {};
    }
    ground_cache_cursor_ = 0;
}

void WorldRuntime::prune_ground_cache() const {
    if (slots_ == nullptr) {
        clear_ground_cache();
        return;
    }
    for (GroundCacheEntry& entry : ground_cache_) {
        if (!entry.valid) {
            continue;
        }
        bool resident = false;
        for (std::size_t slot_index = 0; slot_index < slot_capacity_; ++slot_index) {
            const TileSlot& slot = slots_[slot_index];
            if (slot.loaded && slot.payload != nullptr &&
                slot.coord.x == entry.coord.x && slot.coord.y == entry.coord.y) {
                resident = true;
                break;
            }
        }
        if (!resident) {
            entry = {};
        }
    }
}

bool WorldRuntime::open(const char* root) {
    close();
    return reader_.open(root);
}

void WorldRuntime::close() {
    clear_ground_cache();
    stream_.clear();
    reader_.close();
}

TileUpdateResult WorldRuntime::update(TileCoord center, bool force_full) {
    if (!is_open()) {
        clear_ground_cache();
        return {};
    }
    const TileUpdateResult result = stream_.update(center, force_full);
    prune_ground_cache();
    return result;
}

bool WorldRuntime::ground(float x, float y, float previous_z, float* z) const {
    if (!is_open() || slots_ == nullptr || z == nullptr ||
        !std::isfinite(x) ||
        !std::isfinite(y) || !std::isfinite(previous_z)) {
        return false;
    }
    for (const GroundCacheEntry& cached : ground_cache_) {
        if (!cached.valid) {
            continue;
        }
        for (std::size_t slot_index = 0; slot_index < slot_capacity_; ++slot_index) {
            const TileSlot& slot = slots_[slot_index];
            if (!slot.loaded || slot.payload == nullptr ||
                slot.coord.x != cached.coord.x || slot.coord.y != cached.coord.y) {
                continue;
            }
            const auto* tile = static_cast<const TilePackTile*>(slot.payload);
            if (cached.triangle_index >= tile->info.road_count) {
                break;
            }
            float height = 0.0f;
            float delta = 0.0f;
            if (sample_ground_triangle(tile->road[cached.triangle_index], x, y,
                                       previous_z, height, delta) && delta < 0.5f) {
                *z = height;
                return true;
            }
            break;
        }
    }
    float best_delta = 4.0f;
    bool found = false;
    GroundCacheEntry best_cache{};
    for (std::size_t slot_index = 0; slot_index < slot_capacity_; ++slot_index) {
        const TileSlot& slot = slots_[slot_index];
        if (!slot.loaded || slot.payload == nullptr) {
            continue;
        }
        const auto* tile = static_cast<const TilePackTile*>(slot.payload);
        for (std::uint32_t triangle_index = 0;
             triangle_index < tile->info.road_count; ++triangle_index) {
            const TilePackTriangle& triangle = tile->road[triangle_index];
            float height = 0.0f;
            float delta = 0.0f;
            if (sample_ground_triangle(triangle, x, y, previous_z, height,
                                       delta) && delta < best_delta) {
                best_delta = delta;
                *z = height;
                found = true;
                best_cache = {true, slot.coord, triangle_index};
            }
        }
    }
    if (found) {
        ground_cache_[ground_cache_cursor_] = best_cache;
        ground_cache_cursor_ = (ground_cache_cursor_ + 1) %
                               kGroundCacheCapacity;
    }
    return found;
}

bool WorldRuntime::ground_query(void* context, float x, float y,
                                float previous_z, float* z) {
    return context != nullptr && static_cast<const WorldRuntime*>(context)->ground(
        x, y, previous_z, z);
}

render::WorldRenderStats WorldRuntime::render(
    render::RasterTarget target, const render::WorldCamera& camera,
    render::WorldTextureLookup texture_lookup, void* texture_context,
    render::RenderBackend backend) {
    if (!is_open()) {
        return {};
    }
    return renderer_.render(target, slots_, slot_capacity_, camera,
                            texture_lookup, texture_context, backend);
}

} // namespace nfsmw::world
