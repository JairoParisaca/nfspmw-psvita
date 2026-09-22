#pragma once

#include "nfsmw/render/software_rasterizer.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::render {

struct MapPoint {
    float x = 0.0f;
    float y = 0.0f;
};

struct MapRoadSegment {
    MapPoint start{};
    MapPoint end{};
    std::uint32_t color = 0xffa4a4a4u;
};

struct MapMarker {
    MapPoint position{};
    std::uint32_t color = 0xffffffffu;
    float radius = 3.0f;
};

struct WorldMapView {
    float world_center_x = 0.0f;
    float world_center_y = 0.0f;
    float screen_center_x = 480.0f;
    float screen_center_y = 272.0f;
    float screen_width = 960.0f;
    float screen_height = 544.0f;
    float zoom = 1.0f;
    std::size_t max_segments = 8192;
    std::size_t max_markers = 64;
};

struct WorldMapRenderStats {
    bool valid = false;
    std::size_t segments_considered = 0;
    std::size_t segments_drawn = 0;
    std::size_t segments_clipped = 0;
    std::size_t markers_drawn = 0;
    std::size_t markers_clipped = 0;
};

// Draws a map overlay into a caller-owned framebuffer. It performs no
// allocation and does not touch the depth buffer, so the same primitive can
// be used as a Vita overlay or as a host diagnostic image.
WorldMapRenderStats render_world_map(
    RasterTarget target, const MapRoadSegment* segments,
    std::size_t segment_count, const MapMarker* markers,
    std::size_t marker_count, const WorldMapView& view);

} // namespace nfsmw::render
