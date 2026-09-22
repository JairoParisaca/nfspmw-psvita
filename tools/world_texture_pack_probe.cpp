#include "nfsmw/render/world_texture_pack.hpp"

#include <cstdint>
#include <cstdio>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: nfsmw_world_texture_pack_probe <texture-pack-root>\n");
        return 2;
    }
    std::vector<nfsmw::render::TextureCacheEntry> entries(32);
    nfsmw::render::WorldTextureCache cache(entries.data(), entries.size(),
                                            8u * 1024u * 1024u);
    if (!cache.open(argv[1])) {
        std::fprintf(stderr, "invalid NFTP texture pack: %s\n", argv[1]);
        return 1;
    }
    cache.begin_frame();
    constexpr unsigned sample_count = 8u;
    unsigned samples = 0;
    for (unsigned id = 1; id <= sample_count; ++id) {
        if (cache.lookup(id).pixels != nullptr) {
            ++samples;
        }
    }
    std::printf("records_sampled=%u textures_resident=%zu resident_bytes=%zu "
                "lookup_hits=%zu lookup_misses=%zu\n",
                sample_count, cache.resident_count(), cache.resident_bytes(),
                cache.lookup_hits(), cache.lookup_misses());
    return samples == sample_count ? 0 : 1;
}
