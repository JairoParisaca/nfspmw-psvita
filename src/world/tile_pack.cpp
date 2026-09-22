#include "nfsmw/world/tile_pack.hpp"

#include "nfsmw/platform/file.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nfsmw::world {
namespace {

constexpr std::uint32_t kMaxTiles = 65536u;
constexpr std::uint32_t kMaxWorldTriangles = 150000u;
constexpr std::uint32_t kMaxRoadTriangles = 80000u;
constexpr std::int32_t kMinCoordinate = -256;
constexpr std::int32_t kMaxCoordinateExclusive = 256;
// world.nfp is external streamed data; keep the per-tile allocation bounded
// while allowing a complete textured Rockport pack to exceed 512 MiB.
constexpr std::uint64_t kMaxPackBytes = 768ull * 1024ull * 1024ull;
constexpr unsigned kIndexHeaderBytes = 16u;
constexpr unsigned kIndexEntryBytes = 20u;
constexpr unsigned kTileHeaderBytes = 16u;

void read_u32(const std::uint8_t* bytes, std::uint32_t& value) {
    std::memcpy(&value, bytes, sizeof(value));
}

bool read_exact_file(platform::FileHandle file, void* output, unsigned bytes) {
    auto* cursor = static_cast<std::uint8_t*>(output);
    unsigned remaining = bytes;
    while (remaining != 0) {
        const int amount = platform::read_file(file, cursor, remaining);
        if (amount <= 0 || static_cast<unsigned>(amount) > remaining) {
            return false;
        }
        cursor += amount;
        remaining -= static_cast<unsigned>(amount);
    }
    return true;
}

bool make_path(const char* root, const char* name, char* output,
               std::size_t capacity) {
    if (root == nullptr || name == nullptr || output == nullptr ||
        capacity == 0) {
        return false;
    }
    const int written = std::snprintf(output, capacity, "%s/%s", root, name);
    return written > 0 && static_cast<std::size_t>(written) < capacity;
}

bool valid_coordinate(std::int32_t value) {
    return value >= kMinCoordinate && value < kMaxCoordinateExclusive;
}

} // namespace

TilePackReader::~TilePackReader() { close(); }

bool TilePackReader::read_exact(void* output, unsigned bytes) const {
    return pack_file_ >= 0 && output != nullptr &&
           read_exact_file(pack_file_, output, bytes);
}

bool TilePackReader::read_index(const char* path) {
    const platform::FileHandle file = platform::open_file(
        path, platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }

    std::uint8_t header[kIndexHeaderBytes]{};
    bool ok = read_exact_file(file, header, sizeof(header));
    std::uint32_t version = 0;
    std::uint32_t cell = 0;
    std::uint32_t count = 0;
    if (ok) {
        read_u32(header + 4, version);
        read_u32(header + 8, cell);
        read_u32(header + 12, count);
        ok = std::memcmp(header, "NFWI", 4) == 0 &&
             (version == 2u || version == 3u) && cell == 128u &&
             count > 0 && count <= kMaxTiles;
    }
    if (ok) {
        index_ = static_cast<TilePackIndexEntry*>(
            std::calloc(count, sizeof(TilePackIndexEntry)));
        ok = index_ != nullptr;
    }

    std::uint64_t previous_end = 0;
    for (std::uint32_t i = 0; ok && i < count; ++i) {
        std::uint8_t record[kIndexEntryBytes]{};
        ok = read_exact_file(file, record, sizeof(record));
        std::uint32_t raw_x = 0;
        std::uint32_t raw_y = 0;
        if (ok) {
            read_u32(record + 0, raw_x);
            read_u32(record + 4, raw_y);
            read_u32(record + 8, index_[i].world_count);
            read_u32(record + 12, index_[i].road_count);
            read_u32(record + 16, index_[i].offset);
            std::memcpy(&index_[i].x, &raw_x, sizeof(raw_x));
            std::memcpy(&index_[i].y, &raw_y, sizeof(raw_y));
        }
        if (ok && i != 0 &&
            (index_[i].x < index_[i - 1].x ||
             (index_[i].x == index_[i - 1].x &&
              index_[i].y <= index_[i - 1].y))) {
            ok = false;
        }
        if (ok && (!valid_coordinate(index_[i].x) ||
                   !valid_coordinate(index_[i].y) ||
                   index_[i].world_count > kMaxWorldTriangles ||
                   index_[i].road_count > kMaxRoadTriangles ||
                   (index_[i].world_count == 0 && index_[i].road_count == 0) ||
                   index_[i].offset != previous_end)) {
            ok = false;
        }
        if (ok) {
            const std::uint64_t uv_bytes = version == 3u
                ? static_cast<std::uint64_t>(index_[i].world_count) *
                      sizeof(TilePackUv)
                : 0;
            previous_end += kTileHeaderBytes +
                static_cast<std::uint64_t>(index_[i].world_count) *
                    sizeof(TilePackTriangle) + uv_bytes +
                static_cast<std::uint64_t>(index_[i].road_count) *
                    sizeof(TilePackTriangle);
            if (previous_end > kMaxPackBytes) {
                ok = false;
            }
        }
    }
    if (ok) {
        ok = platform::seek_file(file, 0, platform::SeekEnd) ==
             static_cast<std::int64_t>(kIndexHeaderBytes) +
                 static_cast<std::int64_t>(count) * kIndexEntryBytes;
    }
    platform::close_file(file);
    if (!ok) {
        std::free(index_);
        index_ = nullptr;
        return false;
    }
    header_.textured = version == 3u;
    header_.cell_size = cell;
    header_.tile_count = count;
    header_.pack_bytes = previous_end;
    return true;
}

bool TilePackReader::validate_index() const {
    return index_ != nullptr && header_.tile_count > 0 &&
           header_.tile_count <= kMaxTiles && header_.cell_size == 128u &&
           header_.pack_bytes > 0 && header_.pack_bytes <= kMaxPackBytes;
}

bool TilePackReader::open(const char* root) {
    close();
    char index_path[512]{};
    char pack_path[512]{};
    if (!make_path(root, "world.nfi", index_path, sizeof(index_path)) ||
        !make_path(root, "world.nfp", pack_path, sizeof(pack_path)) ||
        !read_index(index_path) || !validate_index()) {
        close();
        return false;
    }
    pack_file_ = platform::open_file(pack_path, platform::ReadOnly, 0);
    if (pack_file_ < 0 || platform::seek_file(pack_file_, 0,
                                               platform::SeekEnd) !=
                             static_cast<std::int64_t>(header_.pack_bytes)) {
        close();
        return false;
    }
    return platform::seek_file(pack_file_, 0, platform::SeekSet) == 0;
}

void TilePackReader::close() {
    if (pack_file_ >= 0) {
        platform::close_file(pack_file_);
    }
    pack_file_ = -1;
    std::free(index_);
    index_ = nullptr;
    header_ = {};
}

const TilePackIndexEntry* TilePackReader::entry(std::size_t index) const {
    return is_open() && index < header_.tile_count ? &index_[index] : nullptr;
}

const TilePackIndexEntry* TilePackReader::find(TileCoord coord) const {
    if (!is_open()) {
        return nullptr;
    }
    std::size_t low = 0;
    std::size_t high = header_.tile_count;
    while (low < high) {
        const std::size_t middle = low + (high - low) / 2;
        const TilePackIndexEntry& candidate = index_[middle];
        if (candidate.x < coord.x ||
            (candidate.x == coord.x && candidate.y < coord.y)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < header_.tile_count && index_[low].x == coord.x &&
                   index_[low].y == coord.y
               ? &index_[low]
               : nullptr;
}

bool TilePackReader::validate_triangle(
    const TilePackTriangle& triangle) const {
    for (float value : triangle.position) {
        if (!std::isfinite(value) || std::fabs(value) >= 32768.0f) {
            return false;
        }
    }
    return true;
}

bool TilePackReader::validate_uv(const TilePackUv& uv) const {
    if (uv.material > 4096u) {
        return false;
    }
    for (float value : uv.uv) {
        if (!std::isfinite(value) || std::fabs(value) > 4096.0f) {
            return false;
        }
    }
    return true;
}

bool TilePackReader::read_tile(TileCoord coord, std::size_t max_bytes,
                               TilePackTile** tile, std::size_t* bytes) {
    if (tile == nullptr || bytes == nullptr) {
        return false;
    }
    *tile = nullptr;
    *bytes = 0;
    const TilePackIndexEntry* info = find(coord);
    if (info == nullptr) {
        return false;
    }
    const std::size_t uv_bytes = header_.textured
        ? static_cast<std::size_t>(info->world_count) * sizeof(TilePackUv)
        : 0;
    const std::size_t required =
        static_cast<std::size_t>(info->world_count) * sizeof(TilePackTriangle) +
        uv_bytes + static_cast<std::size_t>(info->road_count) *
            sizeof(TilePackTriangle);
    if (required == 0 || required > max_bytes ||
        required > static_cast<std::size_t>(kMaxPackBytes)) {
        return false;
    }
    if (platform::seek_file(pack_file_, info->offset, platform::SeekSet) !=
        static_cast<std::int64_t>(info->offset)) {
        return false;
    }

    std::uint8_t header[kTileHeaderBytes]{};
    std::uint32_t version = 0;
    std::uint32_t world_count = 0;
    std::uint32_t road_count = 0;
    bool ok = read_exact(header, sizeof(header)) &&
              std::memcmp(header, "NFWT", 4) == 0;
    if (ok) {
        read_u32(header + 4, version);
        read_u32(header + 8, world_count);
        read_u32(header + 12, road_count);
        ok = version == (header_.textured ? 2u : 1u) &&
             world_count == info->world_count && road_count == info->road_count;
    }

    TilePackTile* result = nullptr;
    if (ok) {
        result = static_cast<TilePackTile*>(std::calloc(1, sizeof(*result)));
        ok = result != nullptr;
    }
    if (ok) {
        result->info = *info;
        result->textured = header_.textured;
        result->world = static_cast<TilePackTriangle*>(
            std::malloc(static_cast<std::size_t>(world_count) *
                        sizeof(TilePackTriangle)));
        result->road = static_cast<TilePackTriangle*>(
            std::malloc(static_cast<std::size_t>(road_count) *
                        sizeof(TilePackTriangle)));
        result->uv = header_.textured ? static_cast<TilePackUv*>(
            std::malloc(static_cast<std::size_t>(world_count) *
                        sizeof(TilePackUv))) : nullptr;
        ok = (world_count == 0 || result->world != nullptr) &&
             (road_count == 0 || result->road != nullptr) &&
             (!header_.textured || world_count == 0 || result->uv != nullptr);
    }
    if (ok && world_count != 0) {
        ok = read_exact(result->world,
                        world_count * sizeof(TilePackTriangle));
        for (std::uint32_t i = 0; ok && i < world_count; ++i) {
            ok = validate_triangle(result->world[i]);
        }
    }
    if (ok && header_.textured && world_count != 0) {
        ok = read_exact(result->uv, world_count * sizeof(TilePackUv));
        for (std::uint32_t i = 0; ok && i < world_count; ++i) {
            ok = validate_uv(result->uv[i]);
        }
    }
    if (ok && road_count != 0) {
        ok = read_exact(result->road,
                        road_count * sizeof(TilePackTriangle));
        for (std::uint32_t i = 0; ok && i < road_count; ++i) {
            ok = validate_triangle(result->road[i]);
        }
    }
    if (ok) {
        float minimum[3] = {32768.0f, 32768.0f, 32768.0f};
        float maximum[3] = {-32768.0f, -32768.0f, -32768.0f};
        const auto include = [&minimum, &maximum](
                                 const TilePackTriangle& triangle) {
            for (unsigned vertex = 0; vertex < 3; ++vertex) {
                for (unsigned axis = 0; axis < 3; ++axis) {
                    const float value = triangle.position[vertex * 3u + axis];
                    if (value < minimum[axis]) {
                        minimum[axis] = value;
                    }
                    if (value > maximum[axis]) {
                        maximum[axis] = value;
                    }
                }
            }
        };
        for (std::uint32_t i = 0; i < world_count; ++i) {
            include(result->world[i]);
        }
        for (std::uint32_t i = 0; i < road_count; ++i) {
            include(result->road[i]);
        }
        for (unsigned axis = 0; axis < 3; ++axis) {
            result->bounds_center[axis] =
                (minimum[axis] + maximum[axis]) * 0.5f;
        }
        float radius_squared = 0.0f;
        for (unsigned axis = 0; axis < 3; ++axis) {
            const float extent = maximum[axis] - minimum[axis];
            radius_squared += extent * extent;
        }
        result->bounds_radius = std::sqrt(radius_squared) * 0.5f + 0.01f;
        ok = std::isfinite(result->bounds_radius);
    }
    if (!ok) {
        release_tile(result);
        return false;
    }
    *tile = result;
    *bytes = required;
    return true;
}

void TilePackReader::release_tile(TilePackTile* tile) const {
    if (tile == nullptr) {
        return;
    }
    std::free(tile->world);
    std::free(tile->road);
    std::free(tile->uv);
    std::free(tile);
}

TileLoadStatus load_tile_pack(void* context, TileCoord coord,
                              std::size_t max_bytes, TilePayload* payload,
                              std::size_t* bytes) {
    if (payload == nullptr || bytes == nullptr || context == nullptr) {
        return TileLoadStatus::Failed;
    }
    *payload = nullptr;
    *bytes = 0;
    auto* reader = static_cast<TilePackReader*>(context);
    if (reader->find(coord) == nullptr) {
        return TileLoadStatus::Missing;
    }
    TilePackTile* tile = nullptr;
    if (!reader->read_tile(coord, max_bytes, &tile, bytes)) {
        return TileLoadStatus::Failed;
    }
    *payload = tile;
    return TileLoadStatus::Loaded;
}

void unload_tile_pack(void* context, TilePayload payload) {
    if (context == nullptr || payload == nullptr) {
        return;
    }
    static_cast<TilePackReader*>(context)->release_tile(
        static_cast<TilePackTile*>(payload));
}

} // namespace nfsmw::world
