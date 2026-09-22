#include "nfsmw/render/frontend_renderer.hpp"
#include "nfsmw/platform/file.hpp"
#include <cmath>
#include <cstring>
#include <initializer_list>
namespace nfsmw::render {
unsigned FrontendRenderer::logical_x(unsigned value) {
    return kViewportLeft + (value * kViewportWidth) / kLogicalWidth;
}


unsigned FrontendRenderer::logical_y(unsigned value) {
    return kViewportTop + (value * kViewportHeight) / kLogicalHeight;
}


void FrontendRenderer::fill_rect_logical(unsigned left, unsigned top, unsigned width,
                       unsigned height, std::uint32_t color) {
    const unsigned output_left = logical_x(left);
    const unsigned output_top = logical_y(top);
    const unsigned output_right = logical_x(left + width);
    const unsigned output_bottom = logical_y(top + height);
    fill_rect(output_left, output_top,
              output_right > output_left ? output_right - output_left : 1,
              output_bottom > output_top ? output_bottom - output_top : 1,
              color);
}


void FrontendRenderer::fill_rect(unsigned left, unsigned top, unsigned width, unsigned height,
               std::uint32_t color) {
    for (unsigned y = top; y < top + height && y < kScreenHeight; ++y) {
        for (unsigned x = left; x < left + width && x < kScreenWidth; ++x) {
            framebuffer[y * kScreenPitch + x] = color;
        }
    }
}


std::uint32_t FrontendRenderer::display_rgba(std::uint8_t red, std::uint8_t green,
                           std::uint8_t blue, std::uint8_t alpha) {
    return static_cast<std::uint32_t>(red) |
           (static_cast<std::uint32_t>(green) << 8u) |
           (static_cast<std::uint32_t>(blue) << 16u) |
           (static_cast<std::uint32_t>(alpha) << 24u);
}


[[maybe_unused]] void FrontendRenderer::draw_checker(unsigned left, unsigned top, unsigned width,
                                   unsigned height, unsigned cell) {
    const std::uint32_t dark = display_rgba(36, 36, 42, 255);
    const std::uint32_t light = display_rgba(68, 68, 76, 255);
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const bool even = ((x / cell) + (y / cell)) % 2 == 0;
            if (left + x < kScreenWidth && top + y < kScreenHeight) {
                framebuffer[(top + y) * kScreenPitch + left + x] =
                    even ? dark : light;
            }
        }
    }
}


[[maybe_unused]] void FrontendRenderer::draw_texture(const std::uint32_t* pixels, unsigned width,
                                   unsigned height, unsigned left, unsigned top,
                                   unsigned scale) {
    if (pixels == nullptr || width == 0 || height == 0 || scale == 0) {
        return;
    }
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const std::uint32_t source = pixels[y * width + x];
            const std::uint32_t alpha = source >> 24u;
            if (alpha == 0) {
                continue;
            }
            const std::uint32_t source_red = source & 0xffu;
            const std::uint32_t source_green = (source >> 8u) & 0xffu;
            const std::uint32_t source_blue = (source >> 16u) & 0xffu;
            for (unsigned sy = 0; sy < scale; ++sy) {
                for (unsigned sx = 0; sx < scale; ++sx) {
                    const unsigned output_x = left + x * scale + sx;
                    const unsigned output_y = top + y * scale + sy;
                    if (output_x >= kScreenWidth ||
                        output_y >= kScreenHeight) {
                        continue;
                    }
                    const std::uint32_t destination =
                        framebuffer[output_y * kScreenPitch + output_x];
                    const std::uint32_t destination_red = destination & 0xffu;
                    const std::uint32_t destination_green =
                        (destination >> 8u) & 0xffu;
                    const std::uint32_t destination_blue =
                        (destination >> 16u) & 0xffu;
                    const std::uint32_t inverse = 255u - alpha;
                    const auto blend = [alpha, inverse](std::uint32_t src,
                                                         std::uint32_t dst) {
                        return (src * alpha + dst * inverse) / 255u;
                    };
                    framebuffer[output_y * kScreenPitch + output_x] =
                        display_rgba(
                            static_cast<std::uint8_t>(blend(
                                source_red, destination_red)),
                            static_cast<std::uint8_t>(blend(
                                source_green, destination_green)),
                            static_cast<std::uint8_t>(blend(
                                source_blue, destination_blue)),
                            255);
                }
            }
        }
    }
}


void FrontendRenderer::draw_texture_logical(const std::uint32_t* pixels, unsigned width,
                          unsigned height, unsigned left, unsigned top,
                          unsigned target_width, unsigned target_height) {
    if (pixels == nullptr || width == 0 || height == 0 || target_width == 0 ||
        target_height == 0) {
        return;
    }

    const unsigned output_left = logical_x(left);
    const unsigned output_top = logical_y(top);
    const unsigned output_right = logical_x(left + target_width);
    const unsigned output_bottom = logical_y(top + target_height);
    const unsigned output_width = output_right > output_left
        ? output_right - output_left
        : 1;
    const unsigned output_height = output_bottom > output_top
        ? output_bottom - output_top
        : 1;

    for (unsigned y = 0; y < output_height; ++y) {
        const unsigned source_y = (y * height) / output_height;
        for (unsigned x = 0; x < output_width; ++x) {
            const unsigned source_x = (x * width) / output_width;
            const std::uint32_t source = pixels[source_y * width + source_x];
            const std::uint32_t alpha = source >> 24u;
            if (alpha == 0) {
                continue;
            }
            const unsigned output_x = output_left + x;
            const unsigned output_y = output_top + y;
            if (output_x >= kScreenWidth || output_y >= kScreenHeight) {
                continue;
            }
            const std::uint32_t destination =
                framebuffer[output_y * kScreenPitch + output_x];
            const std::uint32_t inverse = 255u - alpha;
            const auto blend = [alpha, inverse](std::uint32_t source_channel,
                                                std::uint32_t destination_channel) {
                return (source_channel * alpha +
                        destination_channel * inverse) / 255u;
            };
            framebuffer[output_y * kScreenPitch + output_x] = display_rgba(
                static_cast<std::uint8_t>(blend(source & 0xffu,
                                                destination & 0xffu)),
                static_cast<std::uint8_t>(blend((source >> 8u) & 0xffu,
                                                (destination >> 8u) & 0xffu)),
                static_cast<std::uint8_t>(blend((source >> 16u) & 0xffu,
                                                (destination >> 16u) & 0xffu)),
                255);
        }
    }
}


int FrontendRenderer::logical_signed_x(int value) {
    return kViewportLeft + (value * static_cast<int>(kViewportWidth)) /
        static_cast<int>(kLogicalWidth);
}


int FrontendRenderer::logical_signed_y(int value) {
    return kViewportTop + (value * static_cast<int>(kViewportHeight)) /
        static_cast<int>(kLogicalHeight);
}


void FrontendRenderer::draw_texture_logical_signed(const std::uint32_t* pixels, unsigned width,
                                 unsigned height, int left, int top,
                                 unsigned target_width,
                                 unsigned target_height) {
    if (pixels == nullptr || width == 0 || height == 0 || target_width == 0 ||
        target_height == 0) {
        return;
    }
    const int output_left = logical_signed_x(left);
    const int output_top = logical_signed_y(top);
    const int output_right = logical_signed_x(
        left + static_cast<int>(target_width));
    const int output_bottom = logical_signed_y(
        top + static_cast<int>(target_height));
    const int output_width = output_right > output_left
        ? output_right - output_left : 1;
    const int output_height = output_bottom > output_top
        ? output_bottom - output_top : 1;
    for (int y = 0; y < output_height; ++y) {
        const unsigned source_y = static_cast<unsigned>(
            (y * static_cast<int>(height)) / output_height);
        for (int x = 0; x < output_width; ++x) {
            const unsigned source_x = static_cast<unsigned>(
                (x * static_cast<int>(width)) / output_width);
            const std::uint32_t source = pixels[source_y * width + source_x];
            const std::uint32_t alpha = source >> 24u;
            if (alpha == 0) {
                continue;
            }
            const int output_x = output_left + x;
            const int output_y = output_top + y;
            if (output_x < 0 || output_y < 0 ||
                output_x >= static_cast<int>(kScreenWidth) ||
                output_y >= static_cast<int>(kScreenHeight)) {
                continue;
            }
            const std::uint32_t destination = framebuffer[
                static_cast<unsigned>(output_y) * kScreenPitch +
                static_cast<unsigned>(output_x)];
            const std::uint32_t inverse = 255u - alpha;
            const auto blend = [alpha, inverse](std::uint32_t source_channel,
                                                std::uint32_t destination_channel) {
                return (source_channel * alpha +
                        destination_channel * inverse) / 255u;
            };
            framebuffer[static_cast<unsigned>(output_y) * kScreenPitch +
                        static_cast<unsigned>(output_x)] = display_rgba(
                static_cast<std::uint8_t>(blend(source & 0xffu,
                                                destination & 0xffu)),
                static_cast<std::uint8_t>(blend((source >> 8u) & 0xffu,
                                                (destination >> 8u) & 0xffu)),
                static_cast<std::uint8_t>(blend((source >> 16u) & 0xffu,
                                                (destination >> 16u) & 0xffu)),
                255);
        }
    }
}


void FrontendRenderer::draw_video_frame(const std::uint32_t* pixels, unsigned width,
                      unsigned height) {
    if (pixels == nullptr || width == 0 || height == 0 ||
        width > kVideoDisplayWidth || height > kVideoDisplayHeight) {
        return;
    }
    const unsigned left = (kScreenWidth - kVideoDisplayWidth) / 2u;
    const unsigned top = (kScreenHeight - kVideoDisplayHeight) / 2u;
    for (unsigned y = 0; y < kScreenHeight; ++y) {
        for (unsigned x = 0; x < kScreenWidth; ++x) {
            framebuffer[y * kScreenPitch + x] = display_rgba(0, 0, 0, 255);
        }
    }
    for (unsigned y = 0; y < kVideoDisplayHeight; ++y) {
        const unsigned source_y = (y * height) / kVideoDisplayHeight;
        for (unsigned x = 0; x < kVideoDisplayWidth; ++x) {
            const unsigned source_x = (x * width) / kVideoDisplayWidth;
            framebuffer[(top + y) * kScreenPitch + left + x] =
                pixels[source_y * width + source_x];
        }
    }
}


void FrontendRenderer::glyph_rows(char value, std::uint8_t rows[7]) {
    for (unsigned i = 0; i < 7; ++i) {
        rows[i] = 0;
    }
    switch (value) {
    case 'B': rows[0] = 0x1e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1e; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x1e; break;
    case 'A': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1f; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x11; break;
    case 'C': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x10; rows[3] = 0x10; rows[4] = 0x10; rows[5] = 0x11; rows[6] = 0x0e; break;
    case 'E': rows[0] = 0x1f; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x1e; rows[4] = 0x10; rows[5] = 0x10; rows[6] = 0x1f; break;
    case 'D': rows[0] = 0x1e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x1e; break;
    case 'F': rows[0] = 0x1f; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x1e; rows[4] = 0x10; rows[5] = 0x10; rows[6] = 0x10; break;
    case 'G': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x10; rows[3] = 0x17; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0f; break;
    case 'H': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1f; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x11; break;
    case 'I': rows[0] = 0x1f; rows[1] = 0x04; rows[2] = 0x04; rows[3] = 0x04; rows[4] = 0x04; rows[5] = 0x04; rows[6] = 0x1f; break;
    case 'J': rows[0] = 0x07; rows[1] = 0x02; rows[2] = 0x02; rows[3] = 0x02; rows[4] = 0x12; rows[5] = 0x12; rows[6] = 0x0c; break;
    case 'K': rows[0] = 0x11; rows[1] = 0x12; rows[2] = 0x14; rows[3] = 0x18; rows[4] = 0x14; rows[5] = 0x12; rows[6] = 0x11; break;
    case 'L': rows[0] = 0x10; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x10; rows[4] = 0x10; rows[5] = 0x10; rows[6] = 0x1f; break;
    case 'M': rows[0] = 0x11; rows[1] = 0x1b; rows[2] = 0x15; rows[3] = 0x15; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x11; break;
    case 'N': rows[0] = 0x11; rows[1] = 0x19; rows[2] = 0x19; rows[3] = 0x15; rows[4] = 0x13; rows[5] = 0x13; rows[6] = 0x11; break;
    case 'O': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0e; break;
    case 'P': rows[0] = 0x1e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1e; rows[4] = 0x10; rows[5] = 0x10; rows[6] = 0x10; break;
    case 'Q': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x15; rows[5] = 0x12; rows[6] = 0x0d; break;
    case 'R': rows[0] = 0x1e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x1e; rows[4] = 0x14; rows[5] = 0x12; rows[6] = 0x11; break;
    case 'S': rows[0] = 0x0f; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x0e; rows[4] = 0x01; rows[5] = 0x01; rows[6] = 0x1e; break;
    case 'T': rows[0] = 0x1f; rows[1] = 0x04; rows[2] = 0x04; rows[3] = 0x04; rows[4] = 0x04; rows[5] = 0x04; rows[6] = 0x04; break;
    case 'U': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0e; break;
    case 'V': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x11; rows[4] = 0x11; rows[5] = 0x0a; rows[6] = 0x04; break;
    case 'W': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x15; rows[4] = 0x15; rows[5] = 0x1b; rows[6] = 0x11; break;
    case 'X': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x0a; rows[3] = 0x04; rows[4] = 0x0a; rows[5] = 0x11; rows[6] = 0x11; break;
    case 'Y': rows[0] = 0x11; rows[1] = 0x11; rows[2] = 0x0a; rows[3] = 0x04; rows[4] = 0x04; rows[5] = 0x04; rows[6] = 0x04; break;
    case 'Z': rows[0] = 0x1f; rows[1] = 0x01; rows[2] = 0x02; rows[3] = 0x04; rows[4] = 0x08; rows[5] = 0x10; rows[6] = 0x1f; break;
    case '0': rows[0] = 0x0e; rows[1] = 0x13; rows[2] = 0x15; rows[3] = 0x15; rows[4] = 0x15; rows[5] = 0x19; rows[6] = 0x0e; break;
    case '1': rows[0] = 0x04; rows[1] = 0x0c; rows[2] = 0x04; rows[3] = 0x04; rows[4] = 0x04; rows[5] = 0x04; rows[6] = 0x0e; break;
    case '2': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x01; rows[3] = 0x02; rows[4] = 0x04; rows[5] = 0x08; rows[6] = 0x1f; break;
    case '3': rows[0] = 0x1e; rows[1] = 0x01; rows[2] = 0x01; rows[3] = 0x0e; rows[4] = 0x01; rows[5] = 0x01; rows[6] = 0x1e; break;
    case '4': rows[0] = 0x02; rows[1] = 0x06; rows[2] = 0x0a; rows[3] = 0x12; rows[4] = 0x1f; rows[5] = 0x02; rows[6] = 0x02; break;
    case '5': rows[0] = 0x1f; rows[1] = 0x10; rows[2] = 0x10; rows[3] = 0x1e; rows[4] = 0x01; rows[5] = 0x01; rows[6] = 0x1e; break;
    case '6': rows[0] = 0x06; rows[1] = 0x08; rows[2] = 0x10; rows[3] = 0x1e; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0e; break;
    case '7': rows[0] = 0x1f; rows[1] = 0x01; rows[2] = 0x02; rows[3] = 0x04; rows[4] = 0x08; rows[5] = 0x08; rows[6] = 0x08; break;
    case '8': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x0e; rows[4] = 0x11; rows[5] = 0x11; rows[6] = 0x0e; break;
    case '9': rows[0] = 0x0e; rows[1] = 0x11; rows[2] = 0x11; rows[3] = 0x0f; rows[4] = 0x01; rows[5] = 0x02; rows[6] = 0x0c; break;
    case ':': rows[1] = 0x04; rows[5] = 0x04; break;
    case '%': rows[0] = 0x19; rows[1] = 0x19; rows[2] = 0x02; rows[3] = 0x04; rows[4] = 0x08; rows[5] = 0x13; rows[6] = 0x13; break;
    case '-': rows[3] = 0x1f; break;
    case '/': rows[0] = 0x01; rows[1] = 0x02; rows[2] = 0x04; rows[3] = 0x08; rows[4] = 0x10; break;
    default: break;
    }
}


void FrontendRenderer::draw_text(const char* text, unsigned left, unsigned top, unsigned scale,
               std::uint32_t color) {
    if (text == nullptr || scale == 0) {
        return;
    }
    unsigned cursor = left;
    for (const char* current = text; *current != '\0'; ++current) {
        if (*current == ' ') {
            cursor += 6 * scale;
            continue;
        }
        std::uint8_t rows[7]{};
        char glyph = *current;
        if (glyph >= 'a' && glyph <= 'z') {
            glyph = static_cast<char>(glyph - ('a' - 'A'));
        }
        glyph_rows(glyph, rows);
        for (unsigned y = 0; y < 7; ++y) {
            for (unsigned x = 0; x < 5; ++x) {
                if ((rows[y] & (1u << (4u - x))) != 0) {
                    fill_rect(cursor + x * scale, top + y * scale, scale,
                              scale, color);
                }
            }
        }
        cursor += 6 * scale;
    }
}


void FrontendRenderer::blend_font_pixel(unsigned left, unsigned top, unsigned width,
                      unsigned height, std::uint8_t alpha,
                      std::uint32_t color) {
    if (alpha == 0 || left >= kScreenWidth || top >= kScreenHeight) {
        return;
    }
    const unsigned right = left + width < kScreenWidth
        ? left + width
        : kScreenWidth;
    const unsigned bottom = top + height < kScreenHeight
        ? top + height
        : kScreenHeight;
    const std::uint32_t color_red = color & 0xffu;
    const std::uint32_t color_green = (color >> 8u) & 0xffu;
    const std::uint32_t color_blue = (color >> 16u) & 0xffu;
    for (unsigned y = top; y < bottom; ++y) {
        for (unsigned x = left; x < right; ++x) {
            const std::uint32_t destination = framebuffer[y * kScreenPitch + x];
            const std::uint32_t destination_red = destination & 0xffu;
            const std::uint32_t destination_green = (destination >> 8u) & 0xffu;
            const std::uint32_t destination_blue = (destination >> 16u) & 0xffu;
            const std::uint32_t inverse = 255u - alpha;
            const auto blend = [alpha, inverse](std::uint32_t source,
                                                 std::uint32_t destination) {
                return (source * alpha + destination * inverse) / 255u;
            };
            framebuffer[y * kScreenPitch + x] = display_rgba(
                static_cast<std::uint8_t>(blend(color_red, destination_red)),
                static_cast<std::uint8_t>(blend(color_green, destination_green)),
                static_cast<std::uint8_t>(blend(color_blue, destination_blue)),
                255);
        }
    }
}


void FrontendRenderer::draw_font_text_logical(const char* text, unsigned left, unsigned top,
                            unsigned scale, std::uint32_t color,
                            const nfsmw::assets::TpkTextureProbe& font,
                            const std::uint32_t* pixels,
                            const nfsmw::assets::FontMetricsProbe& metrics) {
    if (text == nullptr || pixels == nullptr || !font.texture_ok ||
        !metrics.read_ok || font.width == 0 || font.height == 0 ||
        scale == 0) {
        return;
    }

    // FNTF uses a packed atlas, not a 16x16 character grid. The metric table
    // supplies each glyph's rectangle and advance; the atlas alpha is the
    // glyph mask and is tinted with the FEng color passed by the caller.
    unsigned cursor = left;
    for (const char* current = text; *current != '\0'; ++current) {
        const unsigned char code = static_cast<unsigned char>(*current);
        if (code == static_cast<unsigned char>(' ')) {
            cursor += static_cast<unsigned>(metrics.space_advance) * scale;
            continue;
        }
        if (code >= nfsmw::assets::kFontGlyphCapacity ||
            !metrics.glyphs[code].valid) {
            cursor += 8u * scale;
            continue;
        }
        const nfsmw::assets::FontGlyph& glyph = metrics.glyphs[code];
        if (static_cast<unsigned>(glyph.atlas_x) +
                static_cast<unsigned>(glyph.width) > font.width ||
            static_cast<unsigned>(glyph.atlas_y) +
                static_cast<unsigned>(glyph.height) > font.height) {
            cursor += static_cast<unsigned>(glyph.advance) * scale;
            continue;
        }
        for (unsigned y = 0; y < glyph.height; ++y) {
            for (unsigned x = 0; x < glyph.width; ++x) {
                const std::uint32_t source =
                    pixels[(glyph.atlas_y + y) * font.width +
                           glyph.atlas_x + x];
                const std::uint8_t alpha = static_cast<std::uint8_t>(
                    ((source >> 24u) * ((color >> 24u) & 0xffu)) / 255u);
                if (alpha == 0) {
                    continue;
                }
                const unsigned logical_left = cursor + x * scale;
                const unsigned logical_top =
                    top + (static_cast<unsigned>(glyph.top_offset) + y) *
                        scale;
                const unsigned output_left = logical_x(logical_left);
                const unsigned output_top = logical_y(logical_top);
                const unsigned output_right = logical_x(logical_left + scale);
                const unsigned output_bottom = logical_y(logical_top + scale);
                blend_font_pixel(output_left, output_top,
                                 output_right > output_left
                                     ? output_right - output_left
                                     : 1,
                                 output_bottom > output_top
                                     ? output_bottom - output_top
                                     : 1,
                                 alpha, color);
            }
        }
        cursor += static_cast<unsigned>(glyph.advance) * scale;
    }
}


void FrontendRenderer::draw_body_text(const char* text, unsigned left, unsigned top,
                    unsigned scale, std::uint32_t color) {
    if (active_body_font != nullptr && active_body_font_pixels != nullptr &&
        active_body_metrics != nullptr) {
        draw_font_text_logical(text, left, top, scale, color,
                               *active_body_font, active_body_font_pixels,
                               *active_body_metrics);
    }
}

}
