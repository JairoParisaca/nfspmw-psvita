#include "nfsmw/render/world_map.hpp"

#include <algorithm>
#include <cmath>

namespace nfsmw::render {
namespace {

bool finite_view(const WorldMapView& view) {
    const float values[] = {
        view.world_center_x, view.world_center_y, view.screen_center_x,
        view.screen_center_y, view.screen_width, view.screen_height, view.zoom};
    for (const float value : values) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    return view.screen_width > 0.0f && view.screen_height > 0.0f &&
           view.zoom > 0.0f && view.max_segments != 0 &&
           view.max_markers != 0;
}

bool finite_point(const MapPoint& point) {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

MapPoint project(const MapPoint& point, const WorldMapView& view) {
    return {
        view.screen_center_x +
            (point.x - view.world_center_x) * view.zoom,
        view.screen_center_y -
            (point.y - view.world_center_y) * view.zoom,
    };
}

bool clip_line(float& x0, float& y0, float& x1, float& y1,
               float left, float top, float right, float bottom) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    float t0 = 0.0f;
    float t1 = 1.0f;
    const float p[] = {-dx, dx, -dy, dy};
    const float q[] = {x0 - left, right - x0, y0 - top, bottom - y0};
    for (unsigned i = 0; i < 4; ++i) {
        if (std::fabs(p[i]) < 1e-8f) {
            if (q[i] < 0.0f) {
                return false;
            }
            continue;
        }
        const float ratio = q[i] / p[i];
        if (p[i] < 0.0f) {
            if (ratio > t1) {
                return false;
            }
            t0 = std::fmax(t0, ratio);
        } else {
            if (ratio < t0) {
                return false;
            }
            t1 = std::fmin(t1, ratio);
        }
    }
    const float clipped_x0 = x0 + t0 * dx;
    const float clipped_y0 = y0 + t0 * dy;
    const float clipped_x1 = x0 + t1 * dx;
    const float clipped_y1 = y0 + t1 * dy;
    x0 = clipped_x0;
    y0 = clipped_y0;
    x1 = clipped_x1;
    y1 = clipped_y1;
    return std::isfinite(x0) && std::isfinite(y0) && std::isfinite(x1) &&
           std::isfinite(y1);
}

void draw_line(RasterTarget target, float x0, float y0, float x1, float y1,
               std::uint32_t color) {
    int ix0 = static_cast<int>(std::lround(x0));
    int iy0 = static_cast<int>(std::lround(y0));
    const int ix1 = static_cast<int>(std::lround(x1));
    const int iy1 = static_cast<int>(std::lround(y1));
    const int dx = std::abs(ix1 - ix0);
    const int sx = ix0 < ix1 ? 1 : -1;
    const int dy = -std::abs(iy1 - iy0);
    const int sy = iy0 < iy1 ? 1 : -1;
    int error = dx + dy;
    for (;;) {
        if (ix0 >= 0 && iy0 >= 0 &&
            ix0 < static_cast<int>(target.width) &&
            iy0 < static_cast<int>(target.height)) {
            target.pixels[static_cast<std::size_t>(iy0) * target.pitch +
                          static_cast<std::size_t>(ix0)] = color;
        }
        if (ix0 == ix1 && iy0 == iy1) {
            break;
        }
        const int twice = error * 2;
        if (twice >= dy) {
            error += dy;
            ix0 += sx;
        }
        if (twice <= dx) {
            error += dx;
            iy0 += sy;
        }
    }
}

void draw_marker(RasterTarget target, float x, float y, float radius,
                 std::uint32_t color) {
    const int center_x = static_cast<int>(std::lround(x));
    const int center_y = static_cast<int>(std::lround(y));
    const int bounded_radius = std::clamp(
        static_cast<int>(std::ceil(radius)), 1, 32);
    for (int offset_y = -bounded_radius; offset_y <= bounded_radius;
         ++offset_y) {
        for (int offset_x = -bounded_radius; offset_x <= bounded_radius;
             ++offset_x) {
            if (offset_x * offset_x + offset_y * offset_y >
                bounded_radius * bounded_radius) {
                continue;
            }
            const int px = center_x + offset_x;
            const int py = center_y + offset_y;
            if (px >= 0 && py >= 0 &&
                px < static_cast<int>(target.width) &&
                py < static_cast<int>(target.height)) {
                target.pixels[static_cast<std::size_t>(py) * target.pitch +
                              static_cast<std::size_t>(px)] = color;
            }
        }
    }
}

} // namespace

WorldMapRenderStats render_world_map(
    RasterTarget target, const MapRoadSegment* segments,
    std::size_t segment_count, const MapMarker* markers,
    std::size_t marker_count, const WorldMapView& view) {
    WorldMapRenderStats stats{};
    if (target.pixels == nullptr || target.width == 0 || target.height == 0 ||
        target.pitch < target.width || !finite_view(view) ||
        (segment_count != 0 && segments == nullptr) ||
        (marker_count != 0 && markers == nullptr)) {
        return stats;
    }
    const float left = std::fmax(0.0f, view.screen_center_x -
                                          view.screen_width * 0.5f);
    const float top = std::fmax(0.0f, view.screen_center_y -
                                         view.screen_height * 0.5f);
    const float right = std::fmin(static_cast<float>(target.width - 1u),
                                  view.screen_center_x +
                                      view.screen_width * 0.5f);
    const float bottom = std::fmin(static_cast<float>(target.height - 1u),
                                   view.screen_center_y +
                                       view.screen_height * 0.5f);
    if (right < left || bottom < top) {
        return stats;
    }
    const std::size_t segment_limit =
        std::min(segment_count, view.max_segments);
    for (std::size_t i = 0; i < segment_limit; ++i) {
        ++stats.segments_considered;
        if (!finite_point(segments[i].start) ||
            !finite_point(segments[i].end)) {
            ++stats.segments_clipped;
            continue;
        }
        const MapPoint projected_start = project(segments[i].start, view);
        const MapPoint projected_end = project(segments[i].end, view);
        float x0 = projected_start.x;
        float y0 = projected_start.y;
        float x1 = projected_end.x;
        float y1 = projected_end.y;
        if (!clip_line(x0, y0, x1, y1, left, top, right, bottom)) {
            ++stats.segments_clipped;
            continue;
        }
        draw_line(target, x0, y0, x1, y1, segments[i].color);
        ++stats.segments_drawn;
    }
    if (segment_count > segment_limit) {
        stats.segments_clipped += segment_count - segment_limit;
    }
    const std::size_t marker_limit = std::min(marker_count, view.max_markers);
    for (std::size_t i = 0; i < marker_limit; ++i) {
        if (!finite_point(markers[i].position) ||
            !std::isfinite(markers[i].radius)) {
            continue;
        }
        const MapPoint screen = project(markers[i].position, view);
        draw_marker(target, screen.x, screen.y,
                    std::fmax(1.0f, markers[i].radius * view.zoom),
                    markers[i].color);
        ++stats.markers_drawn;
    }
    if (marker_count > marker_limit) {
        stats.markers_clipped = marker_count - marker_limit;
    }
    stats.valid = true;
    return stats;
}

} // namespace nfsmw::render
