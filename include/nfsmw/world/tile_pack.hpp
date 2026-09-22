#pragma once

#include "nfsmw/world/tile_stream.hpp"
#include "nfsmw/platform/file.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::world {

struct TilePackIndexEntry {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t world_count = 0;
    std::uint32_t road_count = 0;
    std::uint32_t offset = 0;
};

struct TilePackTriangle {
    float position[9]{};
    std::uint32_t color = 0;
};

struct TilePackUv {
    float uv[6]{};
    std::uint32_t material = 0;
};

struct TilePackTile {
    TilePackIndexEntry info{};
    TilePackTriangle* world = nullptr;
    TilePackTriangle* road = nullptr;
    TilePackUv* uv = nullptr;
    bool textured = false;
    float bounds_center[3]{};
    float bounds_radius = 0.0f;
};

static_assert(sizeof(TilePackTriangle) == 40,
              "world.nfp triangle wire layout must stay packed");
static_assert(sizeof(TilePackUv) == 28,
              "world.nfp UV wire layout must stay packed");

struct TilePackHeader {
    bool textured = false;
    std::uint32_t cell_size = 0;
    std::uint32_t tile_count = 0;
    std::uint64_t pack_bytes = 0;
};

// Validates and reads the prepared spatial stream used by the reference
// renderer. It owns only the index and one file handle; individual tile data
// is allocated for the TileStream slot that requested it.
class TilePackReader {
public:
    TilePackReader() = default;
    ~TilePackReader();

    TilePackReader(const TilePackReader&) = delete;
    TilePackReader& operator=(const TilePackReader&) = delete;

    bool open(const char* root);
    void close();
    bool is_open() const { return pack_file_ >= 0 && index_ != nullptr; }
    const TilePackHeader& header() const { return header_; }

    const TilePackIndexEntry* entry(std::size_t index) const;
    const TilePackIndexEntry* find(TileCoord coord) const;
    bool read_tile(TileCoord coord, std::size_t max_bytes,
                   TilePackTile** tile, std::size_t* bytes);
    void release_tile(TilePackTile* tile) const;

private:
    bool read_index(const char* path);
    bool validate_index() const;
    bool read_exact(void* output, unsigned bytes) const;
    bool validate_triangle(const TilePackTriangle& triangle) const;
    bool validate_uv(const TilePackUv& uv) const;

    platform::FileHandle pack_file_ = -1;
    TilePackIndexEntry* index_ = nullptr;
    TilePackHeader header_{};
};

TileLoadStatus load_tile_pack(void* context, TileCoord coord,
                              std::size_t max_bytes, TilePayload* payload,
                              std::size_t* bytes);
void unload_tile_pack(void* context, TilePayload payload);

} // namespace nfsmw::world
