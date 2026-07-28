#include "nfsmw/stream_cache.hpp"

#include <limits>
#include <utility>

namespace nfsmw {

const char* stream_priority_name(StreamPriority priority) {
    switch (priority) {
    case StreamPriority::Low:
        return "low";
    case StreamPriority::Normal:
        return "normal";
    case StreamPriority::High:
        return "high";
    }
    return "normal";
}

ResourceStreamCache::ResourceStreamCache(std::filesystem::path source_path,
                                         std::size_t capacity_bytes)
    : source_path_(std::move(source_path)), capacity_bytes_(capacity_bytes) {}

bool ResourceStreamCache::same_range(const ResourceRecord& resource,
                                     std::uint64_t relative_offset,
                                     std::uint64_t length,
                                     const CacheEntry& entry) {
    return resource.data_offset == entry.data_offset &&
           relative_offset == entry.relative_offset && length == entry.length;
}

bool ResourceStreamCache::same_range(const StreamRequest& request,
                                     const ResourceRecord& resource,
                                     std::uint64_t relative_offset,
                                     std::uint64_t length) {
    return request.resource.data_offset == resource.data_offset &&
           request.relative_offset == relative_offset && request.length == length;
}

bool ResourceStreamCache::validate_range(const ResourceRecord& resource,
                                         std::uint64_t relative_offset,
                                         std::uint64_t length,
                                         std::string& error) const {
    error.clear();
    if (relative_offset > resource.size) {
        error = "requested resource offset is outside the resource";
        return false;
    }
    if (length > static_cast<std::uint64_t>(resource.size) - relative_offset) {
        error = "requested resource range exceeds the resource";
        return false;
    }
    if (length > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        error = "requested resource range does not fit in memory";
        return false;
    }
    return true;
}

ResourceStreamCache::CacheEntry* ResourceStreamCache::find_cached(
    const ResourceRecord& resource,
    std::uint64_t relative_offset,
    std::uint64_t length) {
    for (auto& entry : cache_) {
        if (same_range(resource, relative_offset, length, entry)) {
            return &entry;
        }
    }
    return nullptr;
}

void ResourceStreamCache::touch(CacheEntry& entry) {
    ++use_clock_;
    if (use_clock_ == 0) {
        use_clock_ = 1;
        for (auto& candidate : cache_) {
            candidate.last_used = 0;
        }
    }
    entry.last_used = use_clock_;
}

bool ResourceStreamCache::enqueue(const ResourceRecord& resource,
                                  std::uint64_t relative_offset,
                                  std::uint64_t length,
                                  StreamPriority priority,
                                  std::uint64_t& request_id,
                                  std::string& error) {
    request_id = 0;
    if (!validate_range(resource, relative_offset, length, error)) {
        return false;
    }

    if (CacheEntry* entry = find_cached(resource, relative_offset, length)) {
        touch(*entry);
        return true;
    }

    for (const auto& request : pending_) {
        if (same_range(request, resource, relative_offset, length)) {
            request_id = request.id;
            return true;
        }
    }

    StreamRequest request;
    request.id = next_request_id_++;
    if (request.id == 0) {
        request.id = next_request_id_++;
    }
    request.resource = resource;
    request.relative_offset = relative_offset;
    request.length = length;
    request.priority = priority;
    request_id = request.id;
    pending_.push_back(std::move(request));
    return true;
}

bool ResourceStreamCache::process_next(StreamResult& result, std::string& error) {
    result = {};
    error.clear();
    if (pending_.empty()) {
        error = "stream queue is empty";
        return false;
    }

    std::size_t selected = 0;
    for (std::size_t i = 1; i < pending_.size(); ++i) {
        if (static_cast<unsigned int>(pending_[i].priority) >
            static_cast<unsigned int>(pending_[selected].priority)) {
            selected = i;
        }
    }

    StreamRequest request = pending_[selected];
    pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(selected));
    result.request_id = request.id;
    result.resource_name = request.resource.name;
    result.relative_offset = request.relative_offset;

    std::vector<std::uint8_t> bytes;
    if (!read_resource_range(source_path_, request.resource,
                             request.relative_offset, request.length,
                             bytes, error)) {
        result.error = error;
        return false;
    }

    result.bytes = bytes;
    result.success = true;
    store(request, bytes);
    return true;
}

bool ResourceStreamCache::try_get(const ResourceRecord& resource,
                                  std::uint64_t relative_offset,
                                  std::uint64_t length,
                                  std::vector<std::uint8_t>& output) {
    output.clear();
    CacheEntry* entry = find_cached(resource, relative_offset, length);
    if (entry == nullptr) {
        return false;
    }
    touch(*entry);
    output = entry->bytes;
    return true;
}

void ResourceStreamCache::store(const StreamRequest& request,
                                std::vector<std::uint8_t>& bytes) {
    if (bytes.empty() || bytes.size() > capacity_bytes_) {
        return;
    }

    if (CacheEntry* existing = find_cached(request.resource,
                                           request.relative_offset,
                                           request.length)) {
        cached_bytes_ -= existing->bytes.size();
        existing->bytes = bytes;
        cached_bytes_ += existing->bytes.size();
        touch(*existing);
        return;
    }

    while (cached_bytes_ > capacity_bytes_ - bytes.size()) {
        std::size_t oldest = 0;
        for (std::size_t i = 1; i < cache_.size(); ++i) {
            if (cache_[i].last_used < cache_[oldest].last_used) {
                oldest = i;
            }
        }
        cached_bytes_ -= cache_[oldest].bytes.size();
        cache_.erase(cache_.begin() + static_cast<std::ptrdiff_t>(oldest));
    }

    CacheEntry entry;
    entry.data_offset = request.resource.data_offset;
    entry.relative_offset = request.relative_offset;
    entry.length = request.length;
    entry.bytes = bytes;
    cache_.push_back(std::move(entry));
    cached_bytes_ += bytes.size();
    touch(cache_.back());
}

void ResourceStreamCache::clear() {
    pending_.clear();
    cache_.clear();
    cached_bytes_ = 0;
}

} // namespace nfsmw
