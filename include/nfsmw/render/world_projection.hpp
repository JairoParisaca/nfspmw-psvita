#pragma once

#include "nfsmw/render/software_rasterizer.hpp"

#include <cstddef>

namespace nfsmw::render {

struct CameraVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
};

struct ProjectionParameters {
    float center_x = 480.0f;
    float center_y = 272.0f;
    float focal_x = 520.0f;
    float focal_y = 520.0f;
    float viewport_width = 960.0f;
    float viewport_height = 544.0f;
    float near_plane = 0.5f;
    float far_plane = 240.0f;
};

struct SphereBounds {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float radius = 0.0f;
};

// Clips one camera-space triangle against z >= near_plane. The result is a
// convex polygon with at most four vertices, suitable for fan triangulation.
std::size_t clip_triangle_near(const CameraVertex (&vertices)[3],
                               float near_plane,
                               CameraVertex (&clipped)[4]);

// Clips a triangle against both depth planes. The six-vertex buffer is the
// maximum polygon size after two independent plane clips and is still small
// enough to keep on the Vita stack for one submitted triangle.
std::size_t clip_triangle_depth(const CameraVertex (&vertices)[3],
                                float near_plane, float far_plane,
                                CameraVertex (&clipped)[6]);

// Projects a camera-space vertex using the same positive-Z convention used by
// the reference Vita renderer. Larger depth values are farther from the
// camera in this world path; callers that use the frontend convention can
// transform the value before submitting it to their depth buffer.
bool project_vertex(const CameraVertex& vertex,
                    const ProjectionParameters& parameters,
                    ScreenVertex& projected);

// Conservative camera-space frustum test for a cluster. A positive result
// means the cluster may contribute pixels and should proceed to triangle
// clipping; a false result is safe to discard before touching vertex data.
bool sphere_visible(const SphereBounds& sphere,
                    const ProjectionParameters& parameters);

} // namespace nfsmw::render
