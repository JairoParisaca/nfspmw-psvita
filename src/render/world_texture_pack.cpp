#include "nfsmw/render/world_texture_pack.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nfsmw::render {
namespace {

constexpr std::uint32_t kNftpVersion = 2u;
constexpr std::uint32_t kMaxRecords = 4096u;
constexpr unsigned kIndexHeaderBytes = 12u;
constexpr unsigned kRecordBytes = 20u;

bool read_exact(platform::FileHandle file, void* output, unsigned bytes) {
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

void read_u32(const std::uint8_t* bytes, std::uint32_t& value) {
    std::memcpy(&value, bytes, sizeof(value));
}

} // namespace

WorldTexturePack::~WorldTexturePack() { close(); }

bool WorldTexturePack::open(const char* root) {
    close();
    char index_path[512]{};
    char pixels_path[512]{};
    if (!make_path(root, "textures.nfi", index_path, sizeof(index_path)) ||
        !make_path(root, "textures.nft", pixels_path, sizeof(pixels_path))) {
        return false;
    }
    const platform::FileHandle index = platform::open_file(
        index_path, platform::ReadOnly, 0);
    if (index < 0) {
        return false;
    }
    std::uint8_t header[kIndexHeaderBytes]{};
    std::uint32_t version = 0;
    std::uint32_t count = 0;
    bool ok = read_exact(index, header, sizeof(header)) &&
              std::memcmp(header, "NFTP", 4) == 0;
    if (ok) {
        read_u32(header + 4, version);
        read_u32(header + 8, count);
        ok = version == kNftpVersion && count != 0u && count <= kMaxRecords;
    }
    if (ok) {
        const std::int64_t end = platform::seek_file(index, 0,
                                                      platform::SeekEnd);
        ok = end == static_cast<std::int64_t>(kIndexHeaderBytes) +
                      static_cast<std::int64_t>(count) * kRecordBytes &&
             platform::seek_file(index, kIndexHeaderBytes,
                                 platform::SeekSet) == kIndexHeaderBytes;
    }
    if (ok) {
        records_.resize(count);
        for (WorldTextureRecord& record : records_) {
            std::uint8_t raw[kRecordBytes]{};
            ok = read_exact(index, raw, sizeof(raw));
            if (!ok) {
                break;
            }
            read_u32(raw + 0, record.offset);
            read_u32(raw + 4, record.size);
            read_u32(raw + 8, record.width);
            read_u32(raw + 12, record.height);
            std::uint32_t opaque = 0;
            read_u32(raw + 16, opaque);
            record.opaque = opaque != 0u;
            const std::uint64_t expected =
                static_cast<std::uint64_t>(record.width) * record.height * 4u;
            if (record.size != 0u &&
                (record.width == 0u || record.height == 0u ||
                 record.size != expected)) {
                ok = false;
                break;
            }
        }
    }
    platform::close_file(index);
    if (!ok) {
        close();
        return false;
    }
    nft_file_ = platform::open_file(pixels_path, platform::ReadOnly, 0);
    if (nft_file_ < 0) {
        close();
        return false;
    }
    const std::int64_t nft_end = platform::seek_file(
        nft_file_, 0, platform::SeekEnd);
    if (nft_end < 0) {
        close();
        return false;
    }
    nft_bytes_ = static_cast<std::uint64_t>(nft_end);
    if (platform::seek_file(nft_file_, 0, platform::SeekSet) != 0) {
        close();
        return false;
    }
    for (const WorldTextureRecord& record : records_) {
        if (static_cast<std::uint64_t>(record.offset) + record.size >
            nft_bytes_) {
            close();
            return false;
        }
    }
    return true;
}

void WorldTexturePack::close() {
    if (nft_file_ >= 0) {
        platform::close_file(nft_file_);
    }
    nft_file_ = -1;
    nft_bytes_ = 0;
    records_.clear();
}

const WorldTextureRecord* WorldTexturePack::record(std::uint32_t id) const {
    return id != 0u && id <= records_.size() ? &records_[id - 1u] : nullptr;
}

bool WorldTexturePack::load(std::uint32_t id, std::size_t max_bytes,
                            TexturePayload* payload, std::size_t* bytes) {
    if (payload == nullptr || bytes == nullptr) {
        return false;
    }
    *payload = nullptr;
    *bytes = 0;
    const WorldTextureRecord* source = record(id);
    if (nft_file_ < 0 || source == nullptr || source->size == 0u ||
        source->size > max_bytes) {
        return false;
    }
    auto* storage = static_cast<std::uint8_t*>(
        std::malloc(sizeof(WorldTexturePayload) + source->size));
    if (storage == nullptr) {
        return false;
    }
    auto* result = reinterpret_cast<WorldTexturePayload*>(storage);
    result->pixels = reinterpret_cast<std::uint32_t*>(
        storage + sizeof(WorldTexturePayload));
    result->width = source->width;
    result->height = source->height;
    if (platform::seek_file(nft_file_, source->offset, platform::SeekSet) !=
            static_cast<std::int64_t>(source->offset) ||
        !read_exact(nft_file_, result->pixels, source->size)) {
        std::free(storage);
        return false;
    }
    *payload = result;
    *bytes = source->size;
    return true;
}

bool WorldTexturePack::load_callback(void* context, std::uint32_t id,
                                     std::size_t max_bytes,
                                     TexturePayload* payload,
                                     std::size_t* bytes) {
    return context != nullptr && static_cast<WorldTexturePack*>(context)->load(
        id, max_bytes, payload, bytes);
}

void WorldTexturePack::unload_callback(void*, TexturePayload payload) {
    std::free(payload);
}

TextureView WorldTexturePack::view(TexturePayload payload) {
    if (payload == nullptr) {
        return {};
    }
    const auto* texture = static_cast<const WorldTexturePayload*>(payload);
    return {texture->pixels, texture->width, texture->height};
}

WorldTextureCache::WorldTextureCache(TextureCacheEntry* entries,
                                     std::size_t entry_capacity,
                                     std::size_t byte_capacity)
    : pack_(), cache_(entries, entry_capacity, byte_capacity,
                      WorldTexturePack::load_callback,
                      WorldTexturePack::unload_callback, &pack_) {}

WorldTextureCache::~WorldTextureCache() { close(); }

bool WorldTextureCache::open(const char* root) {
    close();
    return pack_.open(root);
}

void WorldTextureCache::close() {
    cache_.clear();
    pack_.close();
    lookup_hits_ = 0;
    lookup_misses_ = 0;
}

void WorldTextureCache::begin_frame() { cache_.begin_frame(); }

bool WorldTextureCache::request(std::uint32_t id, float priority) {
    return cache_.request(id, priority);
}

unsigned WorldTextureCache::prepare(unsigned budget) {
    return cache_.prepare(budget);
}

TextureView WorldTextureCache::lookup(std::uint32_t id) {
    // Mark resident entries as wanted too. This prevents a texture already
    // used earlier in the frame from being evicted while another material is
    // prepared later in the same render pass.
    if (!cache_.request(id, 0.0f)) {
        ++lookup_misses_;
        return {};
    }
    if (!cache_.resident(id) && cache_.prepare(1u) == 0u) {
        ++lookup_misses_;
        return {};
    }
    const TextureView result = WorldTexturePack::view(cache_.get(id));
    if (result.pixels == nullptr) {
        ++lookup_misses_;
        return {};
    }
    ++lookup_hits_;
    return result;
}

} // namespace nfsmw::render
