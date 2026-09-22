#pragma once

#include "nfsmw/render/software_rasterizer.hpp"
#include "nfsmw/render/texture_cache.hpp"
#include "nfsmw/platform/file.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace nfsmw::render {

struct WorldTextureRecord {
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool opaque = false;
};

struct WorldTexturePayload {
    std::uint32_t* pixels = nullptr;
    unsigned width = 0;
    unsigned height = 0;
};

// Reads the generated NFTP atlas without loading it all into memory. One
// request owns one RGBA8 image; TextureCache controls its residency and LRU
// budget, which keeps the same API usable on host and Vita.
class WorldTexturePack {
public:
    WorldTexturePack() = default;
    ~WorldTexturePack();

    WorldTexturePack(const WorldTexturePack&) = delete;
    WorldTexturePack& operator=(const WorldTexturePack&) = delete;

    bool open(const char* root);
    void close();
    bool is_open() const { return nft_file_ >= 0 && !records_.empty(); }
    std::size_t count() const { return records_.size(); }
    const WorldTextureRecord* record(std::uint32_t id) const;

    bool load(std::uint32_t id, std::size_t max_bytes,
              TexturePayload* payload, std::size_t* bytes);
    static bool load_callback(void* context, std::uint32_t id,
                              std::size_t max_bytes, TexturePayload* payload,
                              std::size_t* bytes);
    static void unload_callback(void* context, TexturePayload payload);
    static TextureView view(TexturePayload payload);

private:
    platform::FileHandle nft_file_ = -1;
    std::uint64_t nft_bytes_ = 0;
    std::vector<WorldTextureRecord> records_;
};

// Convenience bridge used by WorldRuntime callers. Lookup lazily requests a
// material and prepares one cache entry, while callers may prefetch with
// request/prepare at frame boundaries for asynchronous Vita loading later.
class WorldTextureCache {
public:
    WorldTextureCache(TextureCacheEntry* entries, std::size_t entry_capacity,
                      std::size_t byte_capacity);
    ~WorldTextureCache();

    WorldTextureCache(const WorldTextureCache&) = delete;
    WorldTextureCache& operator=(const WorldTextureCache&) = delete;

    bool open(const char* root);
    void close();
    void begin_frame();
    bool request(std::uint32_t id, float priority);
    unsigned prepare(unsigned budget);
    TextureView lookup(std::uint32_t id);
    std::size_t resident_count() const { return cache_.resident_count(); }
    std::size_t resident_bytes() const { return cache_.resident_bytes(); }
    std::size_t lookup_hits() const { return lookup_hits_; }
    std::size_t lookup_misses() const { return lookup_misses_; }

private:
    WorldTexturePack pack_;
    TextureCache cache_;
    std::size_t lookup_hits_ = 0;
    std::size_t lookup_misses_ = 0;
};

} // namespace nfsmw::render
