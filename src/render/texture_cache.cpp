#include "nfsmw/render/texture_cache.hpp"

#include <cmath>
#include <limits>

namespace nfsmw::render {

TextureCache::TextureCache(TextureCacheEntry* entries,
                           std::size_t entry_capacity,
                           std::size_t byte_capacity,
                           TextureLoadFunction loader,
                           TextureUnloadFunction unloader,
                           void* context)
    : entries_(entries), entry_capacity_(entry_capacity),
      byte_capacity_(byte_capacity), loader_(loader), unloader_(unloader),
      context_(context) {
    if (entries_ != nullptr) {
        for (std::size_t i = 0; i < entry_capacity_; ++i) {
            entries_[i] = {};
        }
    }
}

TextureCache::~TextureCache() { clear(); }

TextureCacheEntry* TextureCache::find(std::uint32_t id) {
    if (entries_ == nullptr) {
        return nullptr;
    }
    for (std::size_t i = 0; i < entry_capacity_; ++i) {
        if (entries_[i].used && entries_[i].id == id) {
            return &entries_[i];
        }
    }
    return nullptr;
}

const TextureCacheEntry* TextureCache::find(std::uint32_t id) const {
    if (entries_ == nullptr) {
        return nullptr;
    }
    for (std::size_t i = 0; i < entry_capacity_; ++i) {
        if (entries_[i].used && entries_[i].id == id) {
            return &entries_[i];
        }
    }
    return nullptr;
}

TextureCacheEntry* TextureCache::free_entry() {
    if (entries_ == nullptr) {
        return nullptr;
    }
    for (std::size_t i = 0; i < entry_capacity_; ++i) {
        if (!entries_[i].used) {
            entries_[i] = {};
            entries_[i].used = true;
            return &entries_[i];
        }
    }
    // Resource IDs can outnumber the resident metadata table over a long
    // free-roam session. Recycle the least recently used non-resident entry
    // once its frame request has expired; resident or wanted entries remain
    // protected until the normal byte-budget eviction path can release them.
    TextureCacheEntry* victim = nullptr;
    for (std::size_t i = 0; i < entry_capacity_; ++i) {
        TextureCacheEntry& candidate = entries_[i];
        if (!candidate.used || candidate.resident || candidate.wanted) {
            continue;
        }
        if (victim == nullptr || candidate.last_used < victim->last_used) {
            victim = &candidate;
        }
    }
    if (victim != nullptr) {
        *victim = {};
        victim->used = true;
    }
    return victim;
}

void TextureCache::touch(TextureCacheEntry& entry) {
    ++clock_;
    if (clock_ == 0) {
        clock_ = 1;
        for (std::size_t i = 0; i < entry_capacity_; ++i) {
            entries_[i].last_used = 0;
        }
    }
    entry.last_used = clock_;
}

void TextureCache::unload(TextureCacheEntry& entry) {
    if (!entry.resident) {
        return;
    }
    if (unloader_ != nullptr && entry.payload != nullptr) {
        unloader_(context_, entry.payload);
    }
    resident_bytes_ -= entry.bytes;
    --resident_count_;
    entry.resident = false;
    entry.payload = nullptr;
    entry.bytes = 0;
    entry.last_used = 0;
}

bool TextureCache::evict_for(std::size_t required,
                             float requested_priority) {
    if (required > byte_capacity_) {
        return false;
    }
    while (resident_bytes_ > byte_capacity_ - required) {
        TextureCacheEntry* victim = nullptr;
        for (std::size_t i = 0; i < entry_capacity_; ++i) {
            TextureCacheEntry& candidate = entries_[i];
            if (!candidate.resident || candidate.wanted) {
                continue;
            }
            if (victim == nullptr || candidate.last_used < victim->last_used) {
                victim = &candidate;
            }
        }
        if (victim == nullptr) {
            for (std::size_t i = 0; i < entry_capacity_; ++i) {
                TextureCacheEntry& candidate = entries_[i];
                if (!candidate.resident || candidate.priority <=
                    requested_priority + 20.0f) {
                    continue;
                }
                if (victim == nullptr || candidate.priority > victim->priority) {
                    victim = &candidate;
                }
            }
        }
        if (victim == nullptr) {
            return false;
        }
        unload(*victim);
    }
    return true;
}

void TextureCache::begin_frame() {
    if (entries_ == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < entry_capacity_; ++i) {
        if (entries_[i].used) {
            entries_[i].wanted = false;
            entries_[i].priority = std::numeric_limits<float>::infinity();
        }
    }
}

bool TextureCache::request(std::uint32_t id, float priority) {
    if (!std::isfinite(priority)) {
        return false;
    }
    TextureCacheEntry* entry = find(id);
    if (entry == nullptr) {
        entry = free_entry();
    }
    if (entry == nullptr) {
        return false;
    }
    entry->id = id;
    entry->wanted = true;
    if (!std::isfinite(entry->priority) || priority < entry->priority) {
        entry->priority = priority;
    }
    return true;
}

unsigned TextureCache::prepare(unsigned budget) {
    unsigned loaded = 0;
    while (loaded < budget && loader_ != nullptr && entries_ != nullptr) {
        TextureCacheEntry* selected = nullptr;
        for (std::size_t i = 0; i < entry_capacity_; ++i) {
            TextureCacheEntry& candidate = entries_[i];
            if (!candidate.used || candidate.resident || !candidate.wanted ||
                candidate.failed) {
                continue;
            }
            if (selected == nullptr || candidate.priority < selected->priority) {
                selected = &candidate;
            }
        }
        if (selected == nullptr) {
            break;
        }
        TexturePayload payload = nullptr;
        std::size_t bytes = 0;
        if (resident_bytes_ >= byte_capacity_ && !evict_for(1u,
                                                              selected->priority)) {
            break;
        }
        const std::size_t available = resident_bytes_ < byte_capacity_
            ? byte_capacity_ - resident_bytes_ : 0;
        if (!loader_(context_, selected->id, available, &payload, &bytes) ||
            payload == nullptr || bytes == 0 || bytes > byte_capacity_) {
            if (payload != nullptr && unloader_ != nullptr) {
                unloader_(context_, payload);
            }
            selected->failed = true;
            continue;
        }
        if (resident_bytes_ + bytes > byte_capacity_ &&
            !evict_for(bytes, selected->priority)) {
            if (unloader_ != nullptr) {
                unloader_(context_, payload);
            }
            selected->failed = true;
            continue;
        }
        selected->payload = payload;
        selected->bytes = bytes;
        selected->resident = true;
        selected->failed = false;
        resident_bytes_ += bytes;
        ++resident_count_;
        touch(*selected);
        ++loaded;
    }
    return loaded;
}

TexturePayload TextureCache::get(std::uint32_t id) {
    TextureCacheEntry* entry = find(id);
    if (entry == nullptr || !entry->resident) {
        return nullptr;
    }
    touch(*entry);
    return entry->payload;
}

bool TextureCache::resident(std::uint32_t id) const {
    const TextureCacheEntry* entry = find(id);
    return entry != nullptr && entry->resident;
}

void TextureCache::clear_failures() {
    if (entries_ == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < entry_capacity_; ++i) {
        entries_[i].failed = false;
    }
}

void TextureCache::clear() {
    if (entries_ != nullptr) {
        for (std::size_t i = 0; i < entry_capacity_; ++i) {
            unload(entries_[i]);
            entries_[i] = {};
        }
    }
    resident_bytes_ = 0;
    resident_count_ = 0;
}

} // namespace nfsmw::render
