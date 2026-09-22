#pragma once

#include "nfsmw/render/world_texture_pack.hpp"
#include "nfsmw/world/world_runtime.hpp"

#include <cstddef>

namespace nfsmw::world {

// Platform-neutral world composition point. Storage remains owned by the
// caller so the Vita app can place tiles, render primitives and texture cache
// entries in explicitly sized memory pools.
class WorldScene {
public:
    WorldScene(TileSlot* tile_slots, std::size_t tile_slot_capacity,
               render::RenderPrimitive* render_queue,
               std::size_t render_queue_capacity,
               render::TextureCacheEntry* texture_entries,
               std::size_t texture_entry_capacity,
               std::size_t texture_byte_capacity,
               WorldRuntimeConfig config = {});
    ~WorldScene();

    WorldScene(const WorldScene&) = delete;
    WorldScene& operator=(const WorldScene&) = delete;

    bool open(const char* world_root, const char* texture_root = nullptr);
    void close();
    bool is_open() const { return runtime_.is_open(); }
    bool textures_open() const { return textures_open_; }

    TileUpdateResult update(TileCoord center, bool force_full = false);
    bool ground(float x, float y, float previous_z, float* z) const;
    render::WorldRenderStats render(
        render::RasterTarget target, const render::WorldCamera& camera,
        render::RenderBackend backend = {});

    WorldRuntime& runtime() { return runtime_; }
    const WorldRuntime& runtime() const { return runtime_; }
    render::WorldTextureCache& textures() { return textures_; }
    const render::WorldTextureCache& textures() const { return textures_; }

private:
    static render::TextureView texture_lookup(void* context,
                                              std::uint32_t material);

    WorldRuntime runtime_;
    render::WorldTextureCache textures_;
    bool textures_open_ = false;
};

} // namespace nfsmw::world
