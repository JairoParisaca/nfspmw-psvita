#include "nfsmw/render/world_renderer.hpp"

#include <cmath>

namespace nfsmw::render {
namespace {

bool finite_camera(const WorldCamera& camera) {
    return std::isfinite(camera.x) && std::isfinite(camera.y) &&
           std::isfinite(camera.z) && std::isfinite(camera.yaw) &&
           std::isfinite(camera.pitch);
}

bool same_batch(const RenderPrimitive& left, const RenderPrimitive& right) {
    return left.pass == right.pass && left.material == right.material &&
           left.texture.pixels == right.texture.pixels &&
           left.texture.width == right.texture.width &&
           left.texture.height == right.texture.height;
}

} // namespace

WorldRenderer::WorldRenderer(RenderPrimitive* queue_storage,
                             std::size_t queue_capacity,
                             WorldRenderSettings settings)
    : settings_(settings), queue_(queue_storage, queue_capacity) {
    if (settings_.max_triangles == 0) {
        settings_.max_triangles = 1;
    }
}

bool WorldRenderer::world_to_camera(const WorldCamera& camera,
                                    const float (&world)[3],
                                    CameraVertex& view) {
    if (!finite_camera(camera) || !std::isfinite(world[0]) ||
        !std::isfinite(world[1]) || !std::isfinite(world[2])) {
        return false;
    }
    const float cosine_yaw = std::cos(camera.yaw);
    const float sine_yaw = std::sin(camera.yaw);
    const float cosine_pitch = std::cos(camera.pitch);
    const float sine_pitch = std::sin(camera.pitch);
    const float dx = world[0] - camera.x;
    const float dy = world[1] - camera.y;
    const float dz = world[2] - camera.z;
    const float horizontal = dx * cosine_yaw - dy * sine_yaw;
    const float forward = dx * sine_yaw + dy * cosine_yaw;
    view.x = horizontal;
    view.y = dz * cosine_pitch - forward * sine_pitch;
    view.z = forward * cosine_pitch + dz * sine_pitch;
    view.u = 0.0f;
    view.v = 0.0f;
    return std::isfinite(view.x) && std::isfinite(view.y) &&
           std::isfinite(view.z);
}

bool WorldRenderer::world_to_camera(const WorldCamera& camera,
                                    const float (&world)[3],
                                    SphereBounds& view) {
    CameraVertex center{};
    if (!world_to_camera(camera, world, center)) {
        return false;
    }
    view.x = center.x;
    view.y = center.y;
    view.z = center.z;
    return true;
}

bool WorldRenderer::submit_triangle(
    const world::TilePackTriangle& triangle,
    const world::TilePackUv* uv, const WorldCamera& camera,
    TriangleBudget& budget, WorldTextureLookup texture_lookup,
    void* texture_context, WorldRenderStats& stats) {
    CameraVertex input[3]{};
    for (unsigned vertex = 0; vertex < 3; ++vertex) {
        float position[3] = {
            triangle.position[vertex * 3u + 0u],
            triangle.position[vertex * 3u + 1u],
            triangle.position[vertex * 3u + 2u],
        };
        if (!world_to_camera(camera, position, input[vertex])) {
            return false;
        }
        if (uv != nullptr) {
            input[vertex].u = uv->uv[vertex * 2u + 0u];
            input[vertex].v = uv->uv[vertex * 2u + 1u];
        }
    }
    CameraVertex clipped[6]{};
    const std::size_t clipped_count = clip_triangle_depth(
        input, camera.projection.near_plane, camera.projection.far_plane,
        clipped);
    if (clipped_count < 3) {
        return false;
    }

    const std::uint32_t material = uv != nullptr ? uv->material : 0u;
    const TextureView texture = texture_lookup != nullptr
        ? texture_lookup(texture_context, material) : TextureView{};
    for (std::size_t fan = 1; fan + 1 < clipped_count; ++fan) {
        if (budget.take_indices(3) == 0) {
            return false;
        }
        RenderPrimitive primitive{};
        const CameraVertex* source[3] = {
            &clipped[0], &clipped[fan], &clipped[fan + 1]};
        bool projected = true;
        float depth = 0.0f;
        for (unsigned vertex = 0; vertex < 3; ++vertex) {
            projected = projected && project_vertex(
                *source[vertex], camera.projection,
                primitive.vertices[vertex]);
            if (projected) {
                // The world projection keeps positive Z for culling and
                // sorting. The software target uses larger depth as nearer,
                // so reciprocal Z is the explicit backend conversion.
                primitive.vertices[vertex].depth =
                    1.0f / source[vertex]->z;
                depth += source[vertex]->z;
            }
        }
        if (!projected || !std::isfinite(depth)) {
            continue;
        }
        primitive.texture = texture;
        primitive.color = triangle.color;
        primitive.material = material;
        primitive.depth = depth / 3.0f;
        primitive.pass = RenderPass::Opaque;
        if (queue_.submit(primitive)) {
            ++stats.queued_triangles;
        }
    }
    return true;
}

WorldRenderStats WorldRenderer::render(
    RasterTarget target, const world::TileSlot* slots, std::size_t slot_count,
    const WorldCamera& camera, WorldTextureLookup texture_lookup,
    void* texture_context, RenderBackend backend) {
    WorldRenderStats stats{};
    queue_.clear();
    if (slots == nullptr || slot_count == 0 || !finite_camera(camera) ||
        !std::isfinite(camera.projection.near_plane) ||
        !std::isfinite(camera.projection.far_plane)) {
        return stats;
    }
    TriangleBudget budget(settings_.max_triangles);
    bool exhausted = false;
    for (std::size_t slot_index = 0; slot_index < slot_count && !exhausted;
         ++slot_index) {
        const world::TileSlot& slot = slots[slot_index];
        if (!slot.loaded || slot.payload == nullptr) {
            continue;
        }
        const auto* tile = static_cast<const world::TilePackTile*>(
            slot.payload);
        ++stats.tiles_considered;
        float center[3] = {tile->bounds_center[0], tile->bounds_center[1],
                           tile->bounds_center[2]};
        SphereBounds bounds{};
        if (!world_to_camera(camera, center, bounds)) {
            continue;
        }
        bounds.radius = tile->bounds_radius;
        if (!sphere_visible(bounds, camera.projection)) {
            ++stats.tiles_culled;
            continue;
        }
        const auto process = [&](const world::TilePackTriangle* triangles,
                                 std::uint32_t count,
                                 const world::TilePackUv* uvs) {
            for (std::uint32_t i = 0; i < count && !exhausted; ++i) {
                ++stats.input_triangles;
                const world::TilePackUv* uv = uvs != nullptr ? &uvs[i] : nullptr;
                const std::size_t before = queue_.size();
                submit_triangle(triangles[i], uv, camera, budget,
                                texture_lookup, texture_context, stats);
                stats.clipped_triangles += queue_.size() - before;
                exhausted = budget.remaining() == 0;
            }
        };
        process(tile->world, tile->info.world_count,
                tile->textured ? tile->uv : nullptr);
        process(tile->road, tile->info.road_count, nullptr);
    }
    queue_.sort();
    if (backend.submit_batch != nullptr) {
        std::size_t first = 0;
        while (first < queue_.size()) {
            std::size_t end = first + 1;
            while (end < queue_.size() &&
                   same_batch(queue_.data()[first], queue_.data()[end])) {
                ++end;
            }
            const std::size_t requested = end - first;
            const std::size_t submitted = backend.submit_batch(
                backend.context, queue_.data() + first, requested);
            stats.drawn_triangles += submitted > requested ? requested : submitted;
            first = end;
        }
    } else {
        for (std::size_t i = 0; i < queue_.size(); ++i) {
            const RenderPrimitive& primitive = queue_.data()[i];
            const bool drawn = backend.submit != nullptr
                ? backend.submit(backend.context, primitive)
                : rasterize_triangle(target, primitive.vertices, primitive.color,
                                     primitive.texture);
            if (drawn) {
                ++stats.drawn_triangles;
            }
        }
    }
    stats.dropped_triangles = queue_.dropped();
    stats.valid = true;
    return stats;
}

} // namespace nfsmw::render
