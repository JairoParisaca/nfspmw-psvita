#pragma once

#include "nfsmw/platform/file.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

constexpr std::size_t kEventBarrierCapacity = 32;

struct EventBarrierDescriptor {
    char event_id[16]{};
    std::uint32_t spline_ids[kEventBarrierCapacity]{};
    std::uint8_t active[kEventBarrierCapacity]{};
    std::uint8_t count = 0;
};

// Optional, bounded sidecar for event-specific BARRIER_SPLINE references.
// It deliberately stores identifiers only; world-instance mapping remains a
// separate converter so loading this resource cannot alter the drive route.
class EventBarrierCatalog {
public:
    EventBarrierCatalog(EventBarrierDescriptor* events, std::size_t capacity)
        : events_(events), capacity_(capacity) {}

    bool load(const char* path);
    void clear();

    bool loaded() const { return loaded_; }
    std::size_t count() const { return count_; }
    const EventBarrierDescriptor* event(std::size_t index) const;
    const EventBarrierDescriptor* find(const char* event_id) const;

private:
    bool read_exact(platform::FileHandle file, void* output,
                    unsigned bytes) const;
    static bool valid_text(const char* text, std::size_t capacity);

    EventBarrierDescriptor* events_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t count_ = 0;
    bool loaded_ = false;
};

} // namespace nfsmw::drive
