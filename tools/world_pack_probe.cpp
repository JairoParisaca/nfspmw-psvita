#include "nfsmw/world/tile_pack.hpp"

#include <cstdio>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: nfsmw_world_pack_probe <world-pack-root>\n");
        return 2;
    }
    nfsmw::world::TilePackReader reader;
    if (!reader.open(argv[1])) {
        std::fprintf(stderr, "invalid or unavailable world pack: %s\n", argv[1]);
        return 1;
    }
    const auto& header = reader.header();
    std::uint64_t world_triangles = 0;
    std::uint64_t road_triangles = 0;
    for (std::size_t i = 0; i < header.tile_count; ++i) {
        const auto* tile = reader.entry(i);
        if (tile == nullptr) {
            return 1;
        }
        world_triangles += tile->world_count;
        road_triangles += tile->road_count;
    }
    std::printf("tiles=%u cell=%u textured=%u pack_bytes=%llu world_triangles=%llu "
                "road_triangles=%llu\n",
                header.tile_count, header.cell_size, header.textured ? 1u : 0u,
                static_cast<unsigned long long>(header.pack_bytes),
                static_cast<unsigned long long>(world_triangles),
                static_cast<unsigned long long>(road_triangles));
    return 0;
}
