#pragma once

#include "nfsmw/asset_formats.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>

namespace nfsmw {

enum class StreamPriority : std::uint8_t {
    Low = 0,
    Normal = 1,
    High = 2,
};

const char* stream_priority_name(StreamPriority priority);

struct StreamRequest {
    std::uint64_t id = 0;
    ResourceRecord resource;
    std::uint64_t relative_offset = 0;
    std::uint64_t length = 0;
    StreamPriority priority = StreamPriority::Normal;
};

struct StreamResult {
    std::uint64_t request_id = 0;
    std::string resource_name;
    std::uint64_t relative_offset = 0;
    std::vector<std::uint8_t> bytes;
    bool success = false;
    bool from_cache = false;
    std::string error;
};

// Portable first implementation of the Vita streamer. The public API is
// synchronous so it can be tested on the host; the queue and bounded cache
// can later be serviced by a Vita worker thread without changing callers.
class ResourceStreamCache {
public:
    ResourceStreamCache(std::filesystem::path source_path,
                        std::size_t capacity_bytes);

    // Returns request_id == 0 when the exact range is already cached.
    // Duplicate pending ranges reuse their original request id.
    bool enqueue(const ResourceRecord& resource,
                 std::uint64_t relative_offset,
                 std::uint64_t length,
                 StreamPriority priority,
                 std::uint64_t& request_id,
                 std::string& error);

    // Processes the highest-priority pending request. Equal priorities are
    // FIFO. A range larger than the cache budget is still returned, but is not
    // retained in the cache.
    bool process_next(StreamResult& result, std::string& error);

    // Copies an exact cached range and promotes it to the most-recently-used
    // position.
    bool try_get(const ResourceRecord& resource,
                 std::uint64_t relative_offset,
                 std::uint64_t length,
                 std::vector<std::uint8_t>& output);

    void clear();
    std::size_t capacity_bytes() const { return capacity_bytes_; }
    std::size_t cached_bytes() const { return cached_bytes_; }
    std::size_t pending_count() const { return pending_.size(); }

private:
    struct CacheEntry {
        std::uint64_t data_offset = 0;
        std::uint64_t relative_offset = 0;
        std::uint64_t length = 0;
        std::uint64_t last_used = 0;
        std::vector<std::uint8_t> bytes;
    };

    static bool same_range(const ResourceRecord& resource,
                           std::uint64_t relative_offset,
                           std::uint64_t length,
                           const CacheEntry& entry);
    static bool same_range(const StreamRequest& request,
                           const ResourceRecord& resource,
                           std::uint64_t relative_offset,
                           std::uint64_t length);
    bool validate_range(const ResourceRecord& resource,
                        std::uint64_t relative_offset,
                        std::uint64_t length,
                        std::string& error) const;
    CacheEntry* find_cached(const ResourceRecord& resource,
                            std::uint64_t relative_offset,
                            std::uint64_t length);
    void touch(CacheEntry& entry);
    void store(const StreamRequest& request,
               std::vector<std::uint8_t>& bytes);

    std::filesystem::path source_path_;
    std::size_t capacity_bytes_ = 0;
    std::size_t cached_bytes_ = 0;
    std::uint64_t next_request_id_ = 1;
    std::uint64_t use_clock_ = 0;
    std::deque<StreamRequest> pending_;
    std::vector<CacheEntry> cache_;
};

} // namespace nfsmw
