#pragma once

#include "nfsmw/render/render_queue.hpp"
#include "nfsmw/render/render_backend.hpp"
#include "nfsmw/render/triangle_budget.hpp"
#include "nfsmw/render/world_projection.hpp"
#include "nfsmw/world/tile_pack.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::render {

struct WorldCamera {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
    ProjectionParameters projection{};
};

struct WorldRenderSettings {
    unsigned max_triangles = 24000;
};

struct WorldRenderStats {
    bool valid = false;
    std::size_t tiles_considered = 0;
    std::size_t tiles_culled = 0;
    std::size_t input_triangles = 0;
    std::size_t clipped_triangles = 0;
    std::size_t queued_triangles = 0;
    std::size_t drawn_triangles = 0;
    std::size_t dropped_triangles = 0;
};

using WorldTextureLookup = TextureView (*)(void* context,
                                           std::uint32_t material);

// Consumes TileStream payloads and feeds the same bounded RenderQueue used by
// the frontend. It is a software backend today, but the queue is deliberately
// exposed as the hand-off point for a future vita2d/GXM consumer.
class WorldRenderer {
public:
    WorldRenderer(RenderPrimitive* queue_storage, std::size_t queue_capacity,
                  WorldRenderSettings settings = {});

    WorldRenderStats render(
        RasterTarget target, const world::TileSlot* slots,
        std::size_t slot_count, const WorldCamera& camera,
        WorldTextureLookup texture_lookup = nullptr,
        void* texture_context = nullptr,
        RenderBackend backend = {});

    const RenderQueue& queue() const { return queue_; }

private:
    static bool world_to_camera(const WorldCamera& camera,
                                const float (&world)[3],
                                CameraVertex& view);
    static bool world_to_camera(const WorldCamera& camera,
                                const float (&world)[3],
                                SphereBounds& view);
    bool submit_triangle(const world::TilePackTriangle& triangle,
                         const world::TilePackUv* uv, const WorldCamera& camera,
                         TriangleBudget& budget,
                         WorldTextureLookup texture_lookup,
                         void* texture_context, WorldRenderStats& stats);

    WorldRenderSettings settings_{};
    RenderQueue queue_;
};

} // namespace nfsmw::render
