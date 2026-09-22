#include "nfsmw/world/world_runtime.hpp"

#include <cmath>

namespace nfsmw::world {

namespace {

struct SegmentClosest {
    float path_t = 0.0f;
    float wall_t = 0.0f;
    float path_x = 0.0f;
    float path_y = 0.0f;
    float wall_x = 0.0f;
    float wall_y = 0.0f;
    float distance_squared = 0.0f;
    bool intersects = false;
};

float clamp01(float value) {
    return value < 0.0f ? 0.0f : value > 1.0f ? 1.0f : value;
}

float cross2(float ax, float ay, float bx, float by) {
    return ax * by - ay * bx;
}

void consider_closest(SegmentClosest& best, float path_t, float wall_t,
                      float path_x, float path_y, float wall_x,
                      float wall_y) {
    const float dx = path_x - wall_x;
    const float dy = path_y - wall_y;
    const float distance_squared = dx * dx + dy * dy;
    if (!best.intersects && distance_squared < best.distance_squared) {
        best.path_t = path_t;
        best.wall_t = wall_t;
        best.path_x = path_x;
        best.path_y = path_y;
        best.wall_x = wall_x;
        best.wall_y = wall_y;
        best.distance_squared = distance_squared;
    }
}

SegmentClosest closest_segments(float path_ax, float path_ay,
                                float path_bx, float path_by,
                                float wall_ax, float wall_ay,
                                float wall_bx, float wall_by) {
    SegmentClosest best{};
    best.distance_squared = 3.4e38f;
    const float path_dx = path_bx - path_ax;
    const float path_dy = path_by - path_ay;
    const float wall_dx = wall_bx - wall_ax;
    const float wall_dy = wall_by - wall_ay;
    const float determinant = cross2(path_dx, path_dy, wall_dx, wall_dy);
    if (std::fabs(determinant) > 1.0e-7f) {
        const float offset_x = wall_ax - path_ax;
        const float offset_y = wall_ay - path_ay;
        const float path_t = cross2(offset_x, offset_y, wall_dx, wall_dy) /
                             determinant;
        const float wall_t = cross2(offset_x, offset_y, path_dx, path_dy) /
                             determinant;
        if (path_t >= 0.0f && path_t <= 1.0f && wall_t >= 0.0f &&
            wall_t <= 1.0f) {
            best.intersects = true;
            best.path_t = path_t;
            best.wall_t = wall_t;
            best.path_x = path_ax + path_t * path_dx;
            best.path_y = path_ay + path_t * path_dy;
            best.wall_x = best.path_x;
            best.wall_y = best.path_y;
            best.distance_squared = 0.0f;
            return best;
        }
    }

    const float path_length_squared = path_dx * path_dx + path_dy * path_dy;
    const float wall_length_squared = wall_dx * wall_dx + wall_dy * wall_dy;
    const float path_a_t = wall_length_squared > 1.0e-8f
        ? clamp01(((path_ax - wall_ax) * wall_dx +
                   (path_ay - wall_ay) * wall_dy) / wall_length_squared)
        : 0.0f;
    consider_closest(best, 0.0f, path_a_t, path_ax, path_ay,
                     wall_ax + path_a_t * wall_dx,
                     wall_ay + path_a_t * wall_dy);
    const float path_b_t = wall_length_squared > 1.0e-8f
        ? clamp01(((path_bx - wall_ax) * wall_dx +
                   (path_by - wall_ay) * wall_dy) / wall_length_squared)
        : 0.0f;
    consider_closest(best, 1.0f, path_b_t, path_bx, path_by,
                     wall_ax + path_b_t * wall_dx,
                     wall_ay + path_b_t * wall_dy);
    const float wall_a_t = path_length_squared > 1.0e-8f
        ? clamp01(((wall_ax - path_ax) * path_dx +
                   (wall_ay - path_ay) * path_dy) / path_length_squared)
        : 0.0f;
    consider_closest(best, wall_a_t, 0.0f,
                     path_ax + wall_a_t * path_dx,
                     path_ay + wall_a_t * path_dy, wall_ax, wall_ay);
    const float wall_b_t = path_length_squared > 1.0e-8f
        ? clamp01(((wall_bx - path_ax) * path_dx +
                   (wall_by - path_ay) * path_dy) / path_length_squared)
        : 0.0f;
    consider_closest(best, wall_b_t, 1.0f,
                     path_ax + wall_b_t * path_dx,
                     path_ay + wall_b_t * path_dy, wall_bx, wall_by);
    return best;
}

bool world_triangle_contact(const TilePackTriangle& triangle,
                            float from_x, float from_y, float from_z,
                            float to_x, float to_y, float to_z,
                            float radius, WorldContactHit& hit) {
    const float ax = triangle.position[0];
    const float ay = triangle.position[1];
    const float az = triangle.position[2];
    const float bx = triangle.position[3];
    const float by = triangle.position[4];
    const float bz = triangle.position[5];
    const float cx = triangle.position[6];
    const float cy = triangle.position[7];
    const float cz = triangle.position[8];
    const float ux = bx - ax;
    const float uy = by - ay;
    const float uz = bz - az;
    const float vx = cx - ax;
    const float vy = cy - ay;
    const float vz = cz - az;
    const float normal_x = uy * vz - uz * vy;
    const float normal_y = uz * vx - ux * vz;
    const float normal_z = ux * vy - uy * vx;
    const float normal_squared = normal_x * normal_x +
                                 normal_y * normal_y +
                                 normal_z * normal_z;
    const float horizontal_squared = normal_x * normal_x +
                                     normal_y * normal_y;
    // Road and ramp surfaces have a dominant vertical normal. Only the
    // near-vertical faces are candidates for vehicle side contact.
    if (!std::isfinite(normal_squared) || normal_squared < 1.0e-8f ||
        horizontal_squared < 1.0e-8f ||
        normal_z * normal_z > normal_squared * 0.04f) {
        return false;
    }

    const float contact_z = (from_z + to_z) * 0.5f + 0.7f;
    const float minimum_z = std::fmin(az, std::fmin(bz, cz));
    const float maximum_z = std::fmax(az, std::fmax(bz, cz));
    if (!std::isfinite(contact_z) || contact_z < minimum_z - 0.05f ||
        contact_z > maximum_z + 0.05f) {
        return false;
    }

    float cut_x[2]{};
    float cut_y[2]{};
    unsigned cut_count = 0;
    const float points[3][3] = {
        {ax, ay, az}, {bx, by, bz}, {cx, cy, cz}};
    for (unsigned index = 0; index < 3 && cut_count < 2; ++index) {
        const float* first = points[index];
        const float* second = points[(index + 1u) % 3u];
        const bool crosses = (first[2] <= contact_z && second[2] > contact_z) ||
                             (second[2] <= contact_z && first[2] > contact_z);
        if (!crosses || std::fabs(second[2] - first[2]) < 1.0e-7f) {
            continue;
        }
        const float amount = (contact_z - first[2]) /
                             (second[2] - first[2]);
        cut_x[cut_count] = first[0] + amount * (second[0] - first[0]);
        cut_y[cut_count] = first[1] + amount * (second[1] - first[1]);
        ++cut_count;
    }
    if (cut_count != 2) {
        return false;
    }

    const SegmentClosest closest = closest_segments(
        from_x, from_y, to_x, to_y, cut_x[0], cut_y[0], cut_x[1], cut_y[1]);
    const float radius_squared = radius * radius;
    const float before_distance_squared =
        (from_x - closest.wall_x) * (from_x - closest.wall_x) +
        (from_y - closest.wall_y) * (from_y - closest.wall_y);
    const float after_distance_squared =
        (to_x - closest.wall_x) * (to_x - closest.wall_x) +
        (to_y - closest.wall_y) * (to_y - closest.wall_y);
    if (before_distance_squared < radius_squared &&
        after_distance_squared > before_distance_squared + 1.0e-6f) {
        // A car may leave an existing overlap; this prevents a wall from
        // trapping it when the player reverses away from the contact.
        return false;
    }
    if (closest.distance_squared > radius_squared) {
        return false;
    }

    float contact_normal_x = closest.path_x - closest.wall_x;
    float contact_normal_y = closest.path_y - closest.wall_y;
    float normal_length = std::sqrt(contact_normal_x * contact_normal_x +
                                     contact_normal_y * contact_normal_y);
    if (normal_length < 1.0e-5f) {
        contact_normal_x = normal_x;
        contact_normal_y = normal_y;
        normal_length = std::sqrt(horizontal_squared);
    }
    if (normal_length < 1.0e-5f || !std::isfinite(normal_length)) {
        return false;
    }
    contact_normal_x /= normal_length;
    contact_normal_y /= normal_length;
    const float start_to_wall_x = from_x - closest.wall_x;
    const float start_to_wall_y = from_y - closest.wall_y;
    if (contact_normal_x * start_to_wall_x +
            contact_normal_y * start_to_wall_y < 0.0f) {
        contact_normal_x = -contact_normal_x;
        contact_normal_y = -contact_normal_y;
    }
    hit.collided = true;
    hit.normal_x = contact_normal_x;
    hit.normal_y = contact_normal_y;
    hit.fraction = clamp01(closest.path_t);
    return true;
}

bool segment_triangle_contact(const TilePackTriangle& triangle,
                              float from_x, float from_y, float from_z,
                              float to_x, float to_y, float to_z,
                              WorldContactHit& hit) {
    const float edge_one_x = triangle.position[3] - triangle.position[0];
    const float edge_one_y = triangle.position[4] - triangle.position[1];
    const float edge_one_z = triangle.position[5] - triangle.position[2];
    const float edge_two_x = triangle.position[6] - triangle.position[0];
    const float edge_two_y = triangle.position[7] - triangle.position[1];
    const float edge_two_z = triangle.position[8] - triangle.position[2];
    const float ray_x = to_x - from_x;
    const float ray_y = to_y - from_y;
    const float ray_z = to_z - from_z;
    const float cross_x = ray_y * edge_two_z - ray_z * edge_two_y;
    const float cross_y = ray_z * edge_two_x - ray_x * edge_two_z;
    const float cross_z = ray_x * edge_two_y - ray_y * edge_two_x;
    const float determinant = edge_one_x * cross_x +
                              edge_one_y * cross_y +
                              edge_one_z * cross_z;
    if (!std::isfinite(determinant) || std::fabs(determinant) < 1.0e-7f) {
        return false;
    }
    const float inverse = 1.0f / determinant;
    const float offset_x = from_x - triangle.position[0];
    const float offset_y = from_y - triangle.position[1];
    const float offset_z = from_z - triangle.position[2];
    const float first_barycentric = (offset_x * cross_x +
                                     offset_y * cross_y +
                                     offset_z * cross_z) * inverse;
    if (first_barycentric < 0.0f || first_barycentric > 1.0f) {
        return false;
    }
    const float second_cross_x = offset_y * edge_one_z -
                                 offset_z * edge_one_y;
    const float second_cross_y = offset_z * edge_one_x -
                                 offset_x * edge_one_z;
    const float second_cross_z = offset_x * edge_one_y -
                                 offset_y * edge_one_x;
    const float second_barycentric = (ray_x * second_cross_x +
                                      ray_y * second_cross_y +
                                      ray_z * second_cross_z) * inverse;
    if (second_barycentric < 0.0f ||
        first_barycentric + second_barycentric > 1.0f) {
        return false;
    }
    const float fraction = (edge_two_x * second_cross_x +
                            edge_two_y * second_cross_y +
                            edge_two_z * second_cross_z) * inverse;
    if (!std::isfinite(fraction) || fraction < 0.0f || fraction > 1.0f) {
        return false;
    }
    hit.collided = true;
    hit.fraction = fraction;
    return true;
}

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

bool WorldRuntime::sweep_contact(float from_x, float from_y, float from_z,
                                 float to_x, float to_y, float to_z,
                                 float radius, WorldContactHit* hit) const {
    if (!is_open() || slots_ == nullptr || hit == nullptr ||
        !std::isfinite(from_x) || !std::isfinite(from_y) ||
        !std::isfinite(from_z) || !std::isfinite(to_x) ||
        !std::isfinite(to_y) || !std::isfinite(to_z) ||
        !std::isfinite(radius) || radius <= 0.0f || radius > 4.0f) {
        return false;
    }
    *hit = {};
    const float dx = to_x - from_x;
    const float dy = to_y - from_y;
    const float distance_squared = dx * dx + dy * dy;
    if (distance_squared < 1.0e-8f || distance_squared > 24.0f * 24.0f) {
        return false;
    }
    const float minimum_x = std::fmin(from_x, to_x) - radius;
    const float maximum_x = std::fmax(from_x, to_x) + radius;
    const float minimum_y = std::fmin(from_y, to_y) - radius;
    const float maximum_y = std::fmax(from_y, to_y) + radius;
    const int minimum_tile_x = static_cast<int>(std::floor(minimum_x / 128.0f));
    const int maximum_tile_x = static_cast<int>(std::floor(maximum_x / 128.0f));
    const int minimum_tile_y = static_cast<int>(std::floor(minimum_y / 128.0f));
    const int maximum_tile_y = static_cast<int>(std::floor(maximum_y / 128.0f));
    constexpr unsigned kContactTriangleBudget = 8192;
    unsigned candidate_count = 0;
    for (std::size_t slot_index = 0; slot_index < slot_capacity_; ++slot_index) {
        const TileSlot& slot = slots_[slot_index];
        if (!slot.loaded || slot.payload == nullptr ||
            slot.coord.x < minimum_tile_x || slot.coord.x > maximum_tile_x ||
            slot.coord.y < minimum_tile_y || slot.coord.y > maximum_tile_y) {
            continue;
        }
        const auto* tile = static_cast<const TilePackTile*>(slot.payload);
        for (std::uint32_t triangle_index = 0;
             triangle_index < tile->info.world_count; ++triangle_index) {
            const TilePackTriangle& triangle = tile->world[triangle_index];
            float triangle_minimum_x = triangle.position[0];
            float triangle_maximum_x = triangle.position[0];
            float triangle_minimum_y = triangle.position[1];
            float triangle_maximum_y = triangle.position[1];
            for (unsigned vertex = 1; vertex < 3; ++vertex) {
                const float x = triangle.position[vertex * 3u];
                const float y = triangle.position[vertex * 3u + 1u];
                triangle_minimum_x = std::fmin(triangle_minimum_x, x);
                triangle_maximum_x = std::fmax(triangle_maximum_x, x);
                triangle_minimum_y = std::fmin(triangle_minimum_y, y);
                triangle_maximum_y = std::fmax(triangle_maximum_y, y);
            }
            if (triangle_maximum_x < minimum_x || triangle_minimum_x > maximum_x ||
                triangle_maximum_y < minimum_y || triangle_minimum_y > maximum_y) {
                continue;
            }
            if (++candidate_count > kContactTriangleBudget) {
                return hit->collided;
            }
            WorldContactHit candidate{};
            if (world_triangle_contact(triangle, from_x, from_y, from_z,
                                       to_x, to_y, to_z, radius, candidate) &&
                (!hit->collided || candidate.fraction < hit->fraction)) {
                *hit = candidate;
            }
        }
    }
    return hit->collided;
}

bool WorldRuntime::segment_contact(float from_x, float from_y, float from_z,
                                   float to_x, float to_y, float to_z,
                                   WorldContactHit* hit) const {
    if (!is_open() || slots_ == nullptr || hit == nullptr ||
        !std::isfinite(from_x) || !std::isfinite(from_y) ||
        !std::isfinite(from_z) || !std::isfinite(to_x) ||
        !std::isfinite(to_y) || !std::isfinite(to_z)) {
        return false;
    }
    *hit = {};
    const float minimum_x = std::fmin(from_x, to_x);
    const float maximum_x = std::fmax(from_x, to_x);
    const float minimum_y = std::fmin(from_y, to_y);
    const float maximum_y = std::fmax(from_y, to_y);
    const float minimum_z = std::fmin(from_z, to_z);
    const float maximum_z = std::fmax(from_z, to_z);
    const int minimum_tile_x = static_cast<int>(std::floor(minimum_x / 128.0f));
    const int maximum_tile_x = static_cast<int>(std::floor(maximum_x / 128.0f));
    const int minimum_tile_y = static_cast<int>(std::floor(minimum_y / 128.0f));
    const int maximum_tile_y = static_cast<int>(std::floor(maximum_y / 128.0f));
    constexpr unsigned kContactTriangleBudget = 8192;
    unsigned candidate_count = 0;
    for (std::size_t slot_index = 0; slot_index < slot_capacity_; ++slot_index) {
        const TileSlot& slot = slots_[slot_index];
        if (!slot.loaded || slot.payload == nullptr ||
            slot.coord.x < minimum_tile_x || slot.coord.x > maximum_tile_x ||
            slot.coord.y < minimum_tile_y || slot.coord.y > maximum_tile_y) {
            continue;
        }
        const auto* tile = static_cast<const TilePackTile*>(slot.payload);
        for (std::uint32_t triangle_index = 0;
             triangle_index < tile->info.world_count; ++triangle_index) {
            const TilePackTriangle& triangle = tile->world[triangle_index];
            float triangle_minimum_x = triangle.position[0];
            float triangle_maximum_x = triangle.position[0];
            float triangle_minimum_y = triangle.position[1];
            float triangle_maximum_y = triangle.position[1];
            float triangle_minimum_z = triangle.position[2];
            float triangle_maximum_z = triangle.position[2];
            for (unsigned vertex = 1; vertex < 3; ++vertex) {
                const float x = triangle.position[vertex * 3u];
                const float y = triangle.position[vertex * 3u + 1u];
                const float z = triangle.position[vertex * 3u + 2u];
                triangle_minimum_x = std::fmin(triangle_minimum_x, x);
                triangle_maximum_x = std::fmax(triangle_maximum_x, x);
                triangle_minimum_y = std::fmin(triangle_minimum_y, y);
                triangle_maximum_y = std::fmax(triangle_maximum_y, y);
                triangle_minimum_z = std::fmin(triangle_minimum_z, z);
                triangle_maximum_z = std::fmax(triangle_maximum_z, z);
            }
            if (triangle_maximum_x < minimum_x || triangle_minimum_x > maximum_x ||
                triangle_maximum_y < minimum_y || triangle_minimum_y > maximum_y ||
                triangle_maximum_z < minimum_z || triangle_minimum_z > maximum_z) {
                continue;
            }
            if (++candidate_count > kContactTriangleBudget) {
                return hit->collided;
            }
            WorldContactHit candidate{};
            if (segment_triangle_contact(triangle, from_x, from_y, from_z,
                                         to_x, to_y, to_z, candidate) &&
                (!hit->collided || candidate.fraction < hit->fraction)) {
                *hit = candidate;
            }
        }
    }
    return hit->collided;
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
