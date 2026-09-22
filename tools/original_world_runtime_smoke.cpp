#include "nfsmw/world/world_runtime.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace {

bool finite_triangle(const nfsmw::world::TilePackTriangle& triangle) {
    for (float value : triangle.position) {
        if (!std::isfinite(value) || std::fabs(value) >= 32768.0f) {
            return false;
        }
    }
    return true;
}

bool finite_uv(const nfsmw::world::TilePackUv& uv) {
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

struct NftpRecord {
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct NftpTexture {
    bool loaded = false;
    std::vector<std::uint32_t> pixels;
};

struct NftpLookup {
    std::ifstream pixels;
    std::vector<NftpRecord> records;
    std::vector<NftpTexture> textures;
    std::size_t hits = 0;
    std::size_t misses = 0;

    bool open(const char* root) {
        const std::string base(root);
        std::ifstream index(base + "/textures.nfi", std::ios::binary);
        pixels.open(base + "/textures.nft", std::ios::binary);
        if (!index || !pixels) {
            return false;
        }
        char magic[4]{};
        std::uint32_t version = 0;
        std::uint32_t count = 0;
        index.read(magic, sizeof(magic));
        index.read(reinterpret_cast<char*>(&version), sizeof(version));
        index.read(reinterpret_cast<char*>(&count), sizeof(count));
        if (!index || std::string(magic, sizeof(magic)) != "NFTP" ||
            version != 2u || count == 0u || count > 100000u) {
            return false;
        }
        records.resize(count);
        textures.resize(count);
        for (NftpRecord& record : records) {
            std::uint32_t opaque = 0;
            index.read(reinterpret_cast<char*>(&record.offset), sizeof(record.offset));
            index.read(reinterpret_cast<char*>(&record.size), sizeof(record.size));
            index.read(reinterpret_cast<char*>(&record.width), sizeof(record.width));
            index.read(reinterpret_cast<char*>(&record.height), sizeof(record.height));
            index.read(reinterpret_cast<char*>(&opaque), sizeof(opaque));
            if (!index || record.size == 0u || record.width == 0u ||
                record.height == 0u || record.size != record.width * record.height * 4u) {
                // Zero-sized records are valid placeholders for an unresolved
                // source hash; malformed dimensions are rejected below.
                if (record.size != 0u) {
                    return false;
                }
            }
        }
        return true;
    }

    nfsmw::render::TextureView lookup(std::uint32_t id) {
        if (id == 0u || id > records.size()) {
            ++misses;
            return {};
        }
        const std::size_t index = id - 1u;
        const NftpRecord& record = records[index];
        if (record.size == 0u) {
            ++misses;
            return {};
        }
        NftpTexture& texture = textures[index];
        if (!texture.loaded) {
            texture.pixels.resize(record.width * record.height);
            pixels.seekg(record.offset, std::ios::beg);
            pixels.read(reinterpret_cast<char*>(texture.pixels.data()),
                        static_cast<std::streamsize>(record.size));
            if (!pixels) {
                texture.pixels.clear();
                ++misses;
                return {};
            }
            texture.loaded = true;
        }
        ++hits;
        return {texture.pixels.data(), record.width, record.height};
    }
};

nfsmw::render::TextureView nftp_lookup(void* raw, std::uint32_t id) {
    return raw == nullptr ? nfsmw::render::TextureView{}
                          : static_cast<NftpLookup*>(raw)->lookup(id);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) {
        std::fprintf(stderr,
                     "usage: nfsmw_original_world_runtime_smoke <world-pack-root> [texture-pack-root]\n");
        return 2;
    }

    NftpLookup nftp;
    if (argc == 3 && !nftp.open(argv[2])) {
        std::fprintf(stderr, "invalid NFTP texture pack: %s\n", argv[2]);
        return 1;
    }

    nfsmw::world::TilePackReader reader;
    if (!reader.open(argv[1])) {
        std::fprintf(stderr, "invalid world pack: %s\n", argv[1]);
        return 1;
    }

    std::uint64_t world_triangles = 0;
    std::uint64_t road_triangles = 0;
    std::uint64_t uv_records = 0;
    std::uint64_t read_tiles = 0;
    for (std::size_t i = 0; i < reader.header().tile_count; ++i) {
        const nfsmw::world::TilePackIndexEntry* entry = reader.entry(i);
        if (entry == nullptr) {
            return 1;
        }
        nfsmw::world::TilePackTile* tile = nullptr;
        std::size_t bytes = 0;
        if (!reader.read_tile({entry->x, entry->y}, 512u * 1024u * 1024u,
                              &tile, &bytes) || tile == nullptr || bytes == 0) {
            std::fprintf(stderr, "failed reading tile %zu (%d,%d)\n", i,
                         entry->x, entry->y);
            return 1;
        }
        for (std::uint32_t t = 0; t < tile->info.world_count; ++t) {
            if (!finite_triangle(tile->world[t])) {
                reader.release_tile(tile);
                return 1;
            }
        }
        for (std::uint32_t t = 0; t < tile->info.road_count; ++t) {
            if (!finite_triangle(tile->road[t])) {
                reader.release_tile(tile);
                return 1;
            }
        }
        if (tile->textured) {
            if (tile->uv == nullptr) {
                reader.release_tile(tile);
                return 1;
            }
            for (std::uint32_t t = 0; t < tile->info.world_count; ++t) {
                if (!finite_uv(tile->uv[t])) {
                    reader.release_tile(tile);
                    return 1;
                }
            }
            uv_records += tile->info.world_count;
        }
        world_triangles += tile->info.world_count;
        road_triangles += tile->info.road_count;
        ++read_tiles;
        reader.release_tile(tile);
    }

    // Keep the smoke harness representative of Vita-owned storage without
    // placing the full render queue on the host thread stack (Windows stacks
    // are commonly only a few MiB and 24k primitives exceed that budget).
    std::vector<nfsmw::world::TileSlot> slots(9);
    std::vector<nfsmw::render::RenderPrimitive> queue(24000);
    nfsmw::world::WorldRuntimeConfig config{};
    config.stream.radius = 1;
    config.stream.max_loads_per_update = 9;
    config.stream.byte_capacity = 96u * 1024u * 1024u;
    config.render.max_triangles = 24000;
    nfsmw::world::WorldRuntime runtime(
        slots.data(), slots.size(), queue.data(), queue.size(), config);
    if (!runtime.open(argv[1])) {
        std::fprintf(stderr, "world runtime could not open pack\n");
        return 1;
    }
    const auto* first = reader.entry(0);
    if (first == nullptr) {
        return 1;
    }
    const nfsmw::world::TileCoord center{first->x, first->y};
    const auto update = runtime.update(center, true);
    if (!update.success || runtime.stream().resident_count() == 0) {
        std::fprintf(stderr, "world runtime failed to make the first tile resident\n");
        return 1;
    }

    const nfsmw::world::TilePackTile* sample_tile = nullptr;
    for (std::size_t i = 0; i < runtime.stream().slot_capacity(); ++i) {
        const auto* slot = runtime.stream().slot(i);
        if (slot != nullptr && slot->loaded && slot->payload != nullptr) {
            sample_tile = static_cast<const nfsmw::world::TilePackTile*>(
                slot->payload);
            break;
        }
    }
    if (sample_tile == nullptr) {
        std::fprintf(stderr, "world runtime has no resident payload\n");
        return 1;
    }

    constexpr unsigned width = 320;
    constexpr unsigned height = 180;
    std::vector<std::uint32_t> pixels(width * height, 0u);
    std::vector<float> depth(width * height, -1000.0f);
    nfsmw::render::ProjectionParameters projection{};
    projection.center_x = width * 0.5f;
    projection.center_y = height * 0.5f;
    projection.focal_x = width * 0.5f;
    projection.focal_y = width * 0.5f;
    projection.viewport_width = static_cast<float>(width);
    projection.viewport_height = static_cast<float>(height);
    projection.far_plane = 4096.0f;
    const float view_distance = std::max(16.0f, sample_tile->bounds_radius);
    const nfsmw::render::WorldCamera camera{
        sample_tile->bounds_center[0],
        sample_tile->bounds_center[1] - view_distance,
        sample_tile->bounds_center[2] + view_distance * 0.25f,
        0.0f, 0.0f, projection};
    const auto stats = runtime.render(
        {pixels.data(), depth.data(), width, height, width}, camera,
        argc == 3 ? nftp_lookup : nullptr, argc == 3 ? &nftp : nullptr);
    if (!stats.valid || stats.tiles_considered == 0 ||
        stats.input_triangles == 0 || stats.queued_triangles == 0) {
        std::fprintf(stderr,
                     "world runtime rendered no resident source geometry\n");
        return 1;
    }
    const std::size_t colored = static_cast<std::size_t>(std::count_if(
        pixels.begin(), pixels.end(), [](std::uint32_t pixel) {
            return pixel != 0u;
        }));
    if (colored == 0) {
        std::fprintf(stderr, "world runtime produced an empty framebuffer\n");
        return 1;
    }

    std::printf("pack_tiles=%llu world_triangles=%llu road_triangles=%llu "
                "uv_records=%llu resident=%zu input=%zu queued=%zu "
                "drawn=%zu pixels=%zu texture_hits=%zu texture_misses=%zu\n",
                static_cast<unsigned long long>(read_tiles),
                static_cast<unsigned long long>(world_triangles),
                static_cast<unsigned long long>(road_triangles),
                static_cast<unsigned long long>(uv_records),
                runtime.stream().resident_count(), stats.input_triangles,
                stats.queued_triangles, stats.drawn_triangles, colored,
                nftp.hits, nftp.misses);
    runtime.close();
    return 0;
}
