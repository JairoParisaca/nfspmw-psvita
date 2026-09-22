#include "nfsmw/render/world_projection.hpp"

#include <cmath>

namespace nfsmw::render {
namespace {

CameraVertex interpolate(const CameraVertex& left, const CameraVertex& right,
                         float t) {
    return {
        left.x + (right.x - left.x) * t,
        left.y + (right.y - left.y) * t,
        left.z + (right.z - left.z) * t,
        left.u + (right.u - left.u) * t,
        left.v + (right.v - left.v) * t,
    };
}

std::size_t clip_plane(const CameraVertex* input, std::size_t input_count,
                       float plane, bool keep_greater,
                       CameraVertex* output, std::size_t output_capacity) {
    if (input == nullptr || output == nullptr || input_count < 3 ||
        output_capacity == 0) {
        return 0;
    }
    std::size_t count = 0;
    CameraVertex previous = input[input_count - 1];
    bool previous_inside = std::isfinite(previous.z) &&
        (keep_greater ? previous.z >= plane : previous.z <= plane);
    for (std::size_t i = 0; i < input_count; ++i) {
        const CameraVertex current = input[i];
        const bool current_inside = std::isfinite(current.z) &&
            (keep_greater ? current.z >= plane : current.z <= plane);
        if (current_inside != previous_inside) {
            const float denominator = current.z - previous.z;
            if (!std::isfinite(denominator) || std::fabs(denominator) < 1e-8f ||
                count >= output_capacity) {
                return 0;
            }
            const float t = (plane - previous.z) / denominator;
            if (!std::isfinite(t)) {
                return 0;
            }
            output[count++] = interpolate(previous, current, t);
        }
        if (current_inside) {
            if (count >= output_capacity) {
                return 0;
            }
            output[count++] = current;
        }
        previous = current;
        previous_inside = current_inside;
    }
    return count;
}

} // namespace

std::size_t clip_triangle_near(const CameraVertex (&vertices)[3],
                               float near_plane,
                               CameraVertex (&clipped)[4]) {
    if (!std::isfinite(near_plane) || near_plane <= 0.0f) {
        return 0;
    }
    return clip_plane(vertices, 3, near_plane, true, clipped, 4);
}

std::size_t clip_triangle_depth(const CameraVertex (&vertices)[3],
                                float near_plane, float far_plane,
                                CameraVertex (&clipped)[6]) {
    if (!std::isfinite(near_plane) || !std::isfinite(far_plane) ||
        near_plane <= 0.0f || far_plane < near_plane) {
        return 0;
    }
    CameraVertex near_clipped[4]{};
    const std::size_t near_count = clip_plane(
        vertices, 3, near_plane, true, near_clipped, 4);
    if (near_count < 3) {
        return 0;
    }
    return clip_plane(near_clipped, near_count, far_plane, false,
                      clipped, 6);
}

bool project_vertex(const CameraVertex& vertex,
                    const ProjectionParameters& parameters,
                    ScreenVertex& projected) {
    if (!std::isfinite(vertex.x) || !std::isfinite(vertex.y) ||
        !std::isfinite(vertex.z) || !std::isfinite(vertex.u) ||
        !std::isfinite(vertex.v) || !std::isfinite(parameters.center_x) ||
        !std::isfinite(parameters.center_y) ||
        !std::isfinite(parameters.focal_x) ||
        !std::isfinite(parameters.focal_y) ||
        !std::isfinite(parameters.viewport_width) ||
        !std::isfinite(parameters.viewport_height) ||
        !std::isfinite(parameters.near_plane) ||
        !std::isfinite(parameters.far_plane) ||
        parameters.near_plane <= 0.0f || parameters.far_plane <
        parameters.near_plane || vertex.z < parameters.near_plane ||
        vertex.z > parameters.far_plane) {
        return false;
    }
    projected.x = parameters.center_x + parameters.focal_x * vertex.x / vertex.z;
    projected.y = parameters.center_y - parameters.focal_y * vertex.y / vertex.z;
    projected.depth = vertex.z;
    projected.u = vertex.u;
    projected.v = vertex.v;
    return std::isfinite(projected.x) && std::isfinite(projected.y);
}

bool sphere_visible(const SphereBounds& sphere,
                    const ProjectionParameters& parameters) {
    if (!std::isfinite(sphere.x) || !std::isfinite(sphere.y) ||
        !std::isfinite(sphere.z) || !std::isfinite(sphere.radius) ||
        sphere.radius < 0.0f || !std::isfinite(parameters.viewport_width) ||
        !std::isfinite(parameters.viewport_height) ||
        !std::isfinite(parameters.focal_x) ||
        !std::isfinite(parameters.focal_y) ||
        !std::isfinite(parameters.near_plane) ||
        !std::isfinite(parameters.far_plane) ||
        parameters.viewport_width <= 0.0f || parameters.viewport_height <= 0.0f ||
        parameters.focal_x <= 0.0f || parameters.focal_y <= 0.0f ||
        parameters.near_plane <= 0.0f ||
        parameters.far_plane < parameters.near_plane) {
        return false;
    }
    if (sphere.z + sphere.radius < parameters.near_plane ||
        sphere.z - sphere.radius > parameters.far_plane) {
        return false;
    }
    const float left_distance = parameters.focal_x * sphere.x +
        parameters.center_x * sphere.z;
    const float right_distance = (parameters.viewport_width -
        parameters.center_x) * sphere.z - parameters.focal_x * sphere.x;
    const float top_distance = parameters.center_y * sphere.z -
        parameters.focal_y * sphere.y;
    const float bottom_distance = (parameters.viewport_height -
        parameters.center_y) * sphere.z + parameters.focal_y * sphere.y;
    const float left_scale = std::hypot(parameters.focal_x,
                                        parameters.center_x);
    const float right_scale = std::hypot(parameters.focal_x,
                                         parameters.viewport_width -
                                             parameters.center_x);
    const float top_scale = std::hypot(parameters.focal_y,
                                       parameters.center_y);
    const float bottom_scale = std::hypot(parameters.focal_y,
                                          parameters.viewport_height -
                                              parameters.center_y);
    return left_distance >= -sphere.radius * left_scale &&
           right_distance >= -sphere.radius * right_scale &&
           top_distance >= -sphere.radius * top_scale &&
           bottom_distance >= -sphere.radius * bottom_scale;
}

} // namespace nfsmw::render
