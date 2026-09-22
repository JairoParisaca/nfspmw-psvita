#include "nfsmw/app/drive_hud.hpp"

#include <algorithm>
#include <cmath>

namespace nfsmw::app {
namespace {

constexpr std::uint32_t kPanel = 0xcc080b10u;
constexpr std::uint32_t kGold = 0xffd8b14au;
constexpr std::uint32_t kWhite = 0xfff2f2e8u;
constexpr std::uint32_t kGreen = 0xff4fe08au;
constexpr std::uint32_t kRed = 0xff5b4ff0u;
constexpr std::uint32_t kRoad = 0xff8a8a80u;

void pixel(render::RasterTarget target, int x, int y, std::uint32_t color) {
    if (target.pixels == nullptr || x < 0 || y < 0 ||
        x >= static_cast<int>(target.width) ||
        y >= static_cast<int>(target.height)) {
        return;
    }
    target.pixels[static_cast<std::size_t>(y) * target.pitch +
                  static_cast<std::size_t>(x)] = color;
}

void rect(render::RasterTarget target, int left, int top, int width, int height,
          std::uint32_t color) {
    if (width <= 0 || height <= 0) {
        return;
    }
    const int right = std::min(left + width, static_cast<int>(target.width));
    const int bottom = std::min(top + height, static_cast<int>(target.height));
    for (int y = std::max(0, top); y < bottom; ++y) {
        for (int x = std::max(0, left); x < right; ++x) {
            pixel(target, x, y, color);
        }
    }
}

void line(render::RasterTarget target, int x0, int y0, int x1, int y1,
          std::uint32_t color) {
    const int dx = std::abs(x1 - x0);
    const int sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0);
    const int sy = y0 < y1 ? 1 : -1;
    int error = dx + dy;
    for (;;) {
        pixel(target, x0, y0, color);
        if (x0 == x1 && y0 == y1) {
            return;
        }
        const int twice = 2 * error;
        if (twice >= dy) {
            error += dy;
            x0 += sx;
        }
        if (twice <= dx) {
            error += dx;
            y0 += sy;
        }
    }
}

void segment(render::RasterTarget target, int x, int y, int scale,
             unsigned mask, std::uint32_t color) {
    constexpr int kThickness = 2;
    const int length = 6 * scale;
    const int thickness = kThickness * scale;
    const int segments[7][4] = {
        {0, 0, length, thickness},
        {length, 0, thickness, length},
        {length, length, thickness, length},
        {0, 2 * length, length, thickness},
        {-thickness, length, thickness, length},
        {-thickness, 0, thickness, length},
        {0, length, length, thickness},
    };
    for (unsigned index = 0; index < 7; ++index) {
        if ((mask & (1u << index)) != 0) {
            rect(target, x + segments[index][0], y + segments[index][1],
                 segments[index][2], segments[index][3], color);
        }
    }
}

void digit(render::RasterTarget target, int value, int x, int y, int scale,
           std::uint32_t color) {
    constexpr unsigned masks[10] = {
        0x3fu, 0x06u, 0x5bu, 0x4fu, 0x66u,
        0x6du, 0x7du, 0x07u, 0x7fu, 0x6fu};
    segment(target, x, y, scale, masks[static_cast<unsigned>(value) % 10u],
            color);
}

void number(render::RasterTarget target, unsigned value, int x, int y,
            int scale, std::uint32_t color) {
    value = std::min(value, 999u);
    digit(target, static_cast<int>(value / 100u), x, y, scale, color);
    digit(target, static_cast<int>((value / 10u) % 10u),
          x + 9 * scale, y, scale, color);
    digit(target, static_cast<int>(value % 10u),
          x + 18 * scale, y, scale, color);
}

void draw_map(render::RasterTarget target, const DriveHudState& state) {
    constexpr int left = 16;
    constexpr int top = 408;
    constexpr int size = 120;
    rect(target, left, top, size, size, kPanel);
    if (state.player == nullptr || state.race_route == nullptr ||
        !state.race_route->loaded()) {
        return;
    }
    const std::size_t count = state.race_route->point_count();
    const std::size_t stride = std::max<std::size_t>(1, count / 256u);
    const float sine = std::sin(state.player->yaw);
    const float cosine = std::cos(state.player->yaw);
    bool have_previous = false;
    int previous_x = 0;
    int previous_y = 0;
    for (std::size_t index = 0; index < count; index += stride) {
        const drive::Point3* point_value = state.race_route->point(index);
        if (point_value == nullptr) {
            continue;
        }
        const float dx = point_value->x - state.player->position.x;
        const float dy = point_value->y - state.player->position.y;
        const int map_x = left + size / 2 + static_cast<int>(
            (dx * cosine - dy * sine) * 0.28f);
        const int map_y = top + size / 2 - static_cast<int>(
            (dx * sine + dy * cosine) * 0.28f);
        if (have_previous) {
            line(target, previous_x, previous_y, map_x, map_y, kRoad);
        }
        previous_x = map_x;
        previous_y = map_y;
        have_previous = true;
    }
    const int center_x = left + size / 2;
    const int center_y = top + size / 2;
    line(target, center_x - 4, center_y, center_x + 4, center_y, kWhite);
    line(target, center_x, center_y - 4, center_x, center_y + 4, kWhite);
}

} // namespace

void render_drive_hud(render::RasterTarget target, const DriveHudState& state) {
    if (target.pixels == nullptr || target.width == 0 || target.height == 0 ||
        state.player == nullptr) {
        return;
    }
    rect(target, 16, 16, 208, 54, kPanel);
    const unsigned speed = static_cast<unsigned>(std::clamp(
        std::fabs(state.player->speed) * 3.6f, 0.0f, 999.0f));
    number(target, speed, 28, 26, 2, kGold);
    const float speed_fraction = std::clamp(
        std::fabs(state.player->speed) / 72.0f, 0.0f, 1.0f);
    rect(target, 28, 60, 172, 5, 0xff34383au);
    rect(target, 28, 60, static_cast<int>(172.0f * speed_fraction), 5,
         speed_fraction > 0.85f ? kRed : kWhite);

    rect(target, 744, 16, 200, 54, kPanel);
    rect(target, 760, 28, 168, 7, 0xff34383au);
    rect(target, 760, 28, static_cast<int>(168.0f *
        std::clamp(state.player->nitro, 0.0f, 1.0f)), 7, kGreen);
    number(target, static_cast<unsigned>(std::min<std::size_t>(999,
        state.traffic_count)), 850, 47, 1, kWhite);

    if (state.race_route != nullptr && state.race_route->loaded()) {
        rect(target, 272, 16, 432, 18, kPanel);
        const float total = state.race_route->total_length();
        const float progress = total > 0.0f ? std::clamp(
            state.race_distance / total, 0.0f, 1.0f) : 0.0f;
        rect(target, 284, 22, 408, 6, 0xff34383au);
        rect(target, 284, 22, static_cast<int>(408.0f * progress), 6,
             kGold);
        if (state.rival_active && total > 0.0f) {
            const int rival_marker = 284 + static_cast<int>(408.0f *
                std::clamp(state.rival_distance / total, 0.0f, 1.0f));
            rect(target, rival_marker, 18, 3, 14, kRed);
        }
        const std::size_t gate_count = state.race_route->gate_count();
        for (std::size_t index = 0; index < gate_count; ++index) {
            const drive::RaceGate* gate = state.race_route->gate(index);
            if (gate == nullptr || total <= 0.0f) {
                continue;
            }
            const int marker = 284 + static_cast<int>(408.0f *
                std::clamp(gate->distance / total, 0.0f, 1.0f));
            rect(target, marker, 18, 2, 14,
                 index < state.race_gate ? kGreen : kWhite);
        }
    }
    draw_map(target, state);
    if (!state.stream_ok) {
        rect(target, 272, 42, 432, 18, kRed);
    }
}

} // namespace nfsmw::app
