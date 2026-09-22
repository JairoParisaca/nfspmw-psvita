#pragma once

#include "nfsmw/render/world_renderer.hpp"
#include "nfsmw/world/tile_pack.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::world {

struct WorldRuntimeConfig {
    TileStreamConfig stream{};
    render::WorldRenderSettings render{};
};

struct WorldContactHit {
    bool collided = false;
    float normal_x = 0.0f;
    float normal_y = 0.0f;
    float fraction = 1.0f;
};

// Owns the source reader and composes it with the generic residency and
// renderer layers. Slot and queue storage stay with the caller so a Vita
// build can place them in a deliberate memory pool instead of the stack.
class WorldRuntime {
public:
    WorldRuntime(TileSlot* slots, std::size_t slot_capacity,
                 render::RenderPrimitive* queue_storage,
                 std::size_t queue_capacity,
                 WorldRuntimeConfig config = {});
    ~WorldRuntime();

    WorldRuntime(const WorldRuntime&) = delete;
    WorldRuntime& operator=(const WorldRuntime&) = delete;

    bool open(const char* root);
    void close();
    bool is_open() const { return reader_.is_open(); }

    TileUpdateResult update(TileCoord center, bool force_full = false);
    bool ground(float x, float y, float previous_z, float* z) const;
    // Sweeps a bounded horizontal vehicle footprint through resident world
    // triangles. Road-like triangles are ignored by their surface normal.
    bool sweep_contact(float from_x, float from_y, float from_z,
                      float to_x, float to_y, float to_z, float radius,
                      WorldContactHit* hit) const;
    // Two-sided 3D segment test for chase-camera obstruction. It uses the
    // same resident tiles but does not apply the car-height wall filter.
    bool segment_contact(float from_x, float from_y, float from_z,
                         float to_x, float to_y, float to_z,
                         WorldContactHit* hit) const;
    static bool ground_query(void* context, float x, float y,
                             float previous_z, float* z);
    render::WorldRenderStats render(
        render::RasterTarget target, const render::WorldCamera& camera,
        render::WorldTextureLookup texture_lookup = nullptr,
        void* texture_context = nullptr,
        render::RenderBackend backend = {});

    const TileStream& stream() const { return stream_; }
    const TilePackReader& reader() const { return reader_; }

private:
    struct GroundCacheEntry {
        bool valid = false;
        TileCoord coord{};
        std::uint32_t triangle_index = 0;
    };

    void clear_ground_cache() const;
    void prune_ground_cache() const;

    static constexpr std::size_t kGroundCacheCapacity = 8;
    TileSlot* slots_ = nullptr;
    std::size_t slot_capacity_ = 0;
    TilePackReader reader_;
    TileStream stream_;
    render::WorldRenderer renderer_;
    mutable GroundCacheEntry ground_cache_[kGroundCacheCapacity]{};
    mutable std::size_t ground_cache_cursor_ = 0;
};

} // namespace nfsmw::world
