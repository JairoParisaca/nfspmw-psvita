#pragma once

#include <cstddef>
#include <cstdint>

namespace nfsmw::render {

using TexturePayload = void*;
using TextureLoadFunction = bool (*)(void* context, std::uint32_t id,
                                     std::size_t max_bytes,
                                     TexturePayload* payload,
                                     std::size_t* bytes);
using TextureUnloadFunction = void (*)(void* context, TexturePayload payload);

struct TextureCacheEntry {
    bool used = false;
    bool resident = false;
    bool wanted = false;
    bool failed = false;
    std::uint32_t id = 0;
    TexturePayload payload = nullptr;
    std::size_t bytes = 0;
    float priority = 0.0f;
    std::uint64_t last_used = 0;
};

// Bounded texture residency modeled after the reference renderer's 256-entry
// and 16 MiB cache. The payload is deliberately opaque so Vita can store a
// vita2d_texture while host tests use a small allocated buffer.
class TextureCache {
public:
    TextureCache(TextureCacheEntry* entries, std::size_t entry_capacity,
                 std::size_t byte_capacity, TextureLoadFunction loader,
                 TextureUnloadFunction unloader, void* context = nullptr);
    ~TextureCache();

    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;

    void begin_frame();
    bool request(std::uint32_t id, float priority);
    unsigned prepare(unsigned budget);
    TexturePayload get(std::uint32_t id);
    bool resident(std::uint32_t id) const;
    void clear_failures();
    void clear();

    std::size_t resident_bytes() const { return resident_bytes_; }
    std::size_t resident_count() const { return resident_count_; }

private:
    TextureCacheEntry* find(std::uint32_t id);
    const TextureCacheEntry* find(std::uint32_t id) const;
    TextureCacheEntry* free_entry();
    bool evict_for(std::size_t required, float requested_priority);
    void touch(TextureCacheEntry& entry);
    void unload(TextureCacheEntry& entry);

    TextureCacheEntry* entries_ = nullptr;
    std::size_t entry_capacity_ = 0;
    std::size_t byte_capacity_ = 0;
    TextureLoadFunction loader_ = nullptr;
    TextureUnloadFunction unloader_ = nullptr;
    void* context_ = nullptr;
    std::size_t resident_bytes_ = 0;
    std::size_t resident_count_ = 0;
    std::uint64_t clock_ = 0;
};

} // namespace nfsmw::render
