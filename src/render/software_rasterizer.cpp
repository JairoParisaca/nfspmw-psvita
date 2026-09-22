#include "nfsmw/render/software_rasterizer.hpp"
#include <cmath>
namespace nfsmw::render {
namespace {
std::uint32_t display_rgba(std::uint8_t r,std::uint8_t g,std::uint8_t b,std::uint8_t a) {
    return r | (std::uint32_t(g)<<8) | (std::uint32_t(b)<<16) | (std::uint32_t(a)<<24);
}
}
bool rasterize_triangle(RasterTarget target, const ScreenVertex (&vertices)[3],
                        std::uint32_t color, TextureView texture) {
    if (!target.pixels || !target.depth || !target.width || !target.height ||
        target.pitch < target.width) return false;
    for (const auto& v : vertices) {
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.depth) ||
            !std::isfinite(v.u) || !std::isfinite(v.v)) return false;
    }
    const auto& a = vertices[0]; const auto& b = vertices[1]; const auto& c = vertices[2];
    const float x0=a.x, y0=a.y, z0=a.depth, u0=a.u, v0=a.v;
    const float x1=b.x, y1=b.y, z1=b.depth, u1=b.u, v1=b.v;
    const float x2=c.x, y2=c.y, z2=c.depth, u2=c.u, v2=c.v;
    // Trivial side-plane rejection, as in the reference renderer's submission path.
    if (std::fmax(x0,std::fmax(x1,x2)) < 0 || std::fmin(x0,std::fmin(x1,x2)) >= target.width ||
        std::fmax(y0,std::fmax(y1,y2)) < 0 || std::fmin(y0,std::fmin(y1,y2)) >= target.height) return false;
    const float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (!std::isfinite(area) || std::fabs(area) < 0.01f) {
        return false;
    }
    int min_x = static_cast<int>(std::floor(std::fmax(0.0f, std::fmin(static_cast<float>(target.width - 1u), std::fmin(x0, std::fmin(x1, x2))))));
    int max_x = static_cast<int>(std::ceil(std::fmax(0.0f, std::fmin(static_cast<float>(target.width - 1u), std::fmax(x0, std::fmax(x1, x2))))));
    int min_y = static_cast<int>(std::floor(std::fmax(0.0f, std::fmin(static_cast<float>(target.height - 1u), std::fmin(y0, std::fmin(y1, y2))))));
    int max_y = static_cast<int>(std::ceil(std::fmax(0.0f, std::fmin(static_cast<float>(target.height - 1u), std::fmax(y0, std::fmax(y1, y2))))));
    min_x = min_x < 0 ? 0 : min_x;
    min_y = min_y < 0 ? 0 : min_y;
    max_x = max_x >= static_cast<int>(target.width)
        ? static_cast<int>(target.width) - 1 : max_x;
    max_y = max_y >= static_cast<int>(target.height)
        ? static_cast<int>(target.height) - 1 : max_y;
    if (min_x > max_x || min_y > max_y) {
        return false;
    }
    bool touched = false;
    for (int y = min_y; y <= max_y; ++y) {
        for (int x = min_x; x <= max_x; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float py = static_cast<float>(y) + 0.5f;
            const float w0 = ((x1 - px) * (y2 - py) -
                              (y1 - py) * (x2 - px)) / area;
            const float w1 = ((x2 - px) * (y0 - py) -
                              (y2 - py) * (x0 - px)) / area;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                continue;
            }
            const float depth = w0 * z0 + w1 * z1 + w2 * z2;
            const std::size_t pixel = static_cast<std::size_t>(y) *
                                      target.pitch +
                                      static_cast<std::size_t>(x);
            if (depth <= target.depth[pixel]) {
                continue;
            }
            target.depth[pixel] = depth;
            if (texture.pixels != nullptr && texture.width != 0 && texture.height != 0) {
                const float u = w0 * u0 + w1 * u1 + w2 * u2;
                const float v = w0 * v0 + w1 * v1 + w2 * v2;
                const float wrapped_u = u - std::floor(u);
                const float wrapped_v = v - std::floor(v);
                const unsigned texture_x = static_cast<unsigned>(
                    wrapped_u * static_cast<float>(texture.width - 1u));
                const unsigned texture_y = static_cast<unsigned>(
                    wrapped_v * static_cast<float>(texture.height - 1u));
                const std::uint32_t sampled =
                    texture.pixels[texture_y * texture.width + texture_x];
                const unsigned light_red = color & 0xffu;
                const unsigned light_green = (color >> 8u) & 0xffu;
                const unsigned light_blue = (color >> 16u) & 0xffu;
                const unsigned sample_red = sampled & 0xffu;
                const unsigned sample_green = (sampled >> 8u) & 0xffu;
                const unsigned sample_blue = (sampled >> 16u) & 0xffu;
                target.pixels[pixel] = display_rgba(
                    static_cast<std::uint8_t>(sample_red * light_red / 255u),
                    static_cast<std::uint8_t>(sample_green * light_green /
                                               255u),
                    static_cast<std::uint8_t>(sample_blue * light_blue /
                                              255u),
                    255u);
            } else {
                target.pixels[pixel] = color;
            }
            touched = true;
        }
    }
    return touched;
}
}
