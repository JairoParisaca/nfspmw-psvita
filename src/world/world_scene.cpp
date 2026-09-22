#include "nfsmw/world/world_scene.hpp"

namespace nfsmw::world {

WorldScene::WorldScene(TileSlot* tile_slots, std::size_t tile_slot_capacity,
                       render::RenderPrimitive* render_queue,
                       std::size_t render_queue_capacity,
                       render::TextureCacheEntry* texture_entries,
                       std::size_t texture_entry_capacity,
                       std::size_t texture_byte_capacity,
                       WorldRuntimeConfig config)
    : runtime_(tile_slots, tile_slot_capacity, render_queue,
               render_queue_capacity, config),
      textures_(texture_entries, texture_entry_capacity,
                texture_byte_capacity) {}

WorldScene::~WorldScene() { close(); }

bool WorldScene::open(const char* world_root, const char* texture_root) {
    close();
    if (!runtime_.open(world_root)) {
        return false;
    }
    if (texture_root != nullptr && texture_root[0] != '\0') {
        textures_open_ = textures_.open(texture_root);
        if (!textures_open_) {
            runtime_.close();
            return false;
        }
    }
    return true;
}

void WorldScene::close() {
    textures_open_ = false;
    textures_.close();
    runtime_.close();
}

TileUpdateResult WorldScene::update(TileCoord center, bool force_full) {
    return runtime_.update(center, force_full);
}

bool WorldScene::ground(float x, float y, float previous_z, float* z) const {
    return runtime_.ground(x, y, previous_z, z);
}

render::WorldRenderStats WorldScene::render(
    render::RasterTarget target, const render::WorldCamera& camera,
    render::RenderBackend backend) {
    textures_.begin_frame();
    return runtime_.render(
        target, camera, textures_open_ ? texture_lookup : nullptr,
        textures_open_ ? &textures_ : nullptr, backend);
}

render::TextureView WorldScene::texture_lookup(void* context,
                                               std::uint32_t material) {
    return context == nullptr
        ? render::TextureView{}
        : static_cast<render::WorldTextureCache*>(context)->lookup(material);
}

} // namespace nfsmw::world
