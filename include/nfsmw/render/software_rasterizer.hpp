#pragma once
#include <cstddef>
#include <cstdint>

namespace nfsmw::render {
struct RasterTarget {
    std::uint32_t* pixels;
    float* depth;
    unsigned width, height, pitch;
};
struct TextureView {
    const std::uint32_t* pixels = nullptr;
    unsigned width = 0, height = 0;
};
struct ScreenVertex {
    float x, y, depth;
    float u = 0, v = 0;
};
// Frontend convention: larger depth is nearer; orthographic UV interpolation.
// Pixel storage must contain pitch * height elements. No SDK or asset ownership.
bool rasterize_triangle(RasterTarget target, const ScreenVertex (&vertices)[3],
                        std::uint32_t color, TextureView texture = {});
} // namespace nfsmw::render
