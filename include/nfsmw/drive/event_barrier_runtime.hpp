#pragma once

#include "nfsmw/drive/event_barrier_catalog.hpp"
#include "nfsmw/drive/race_route.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

struct EventBarrierMarker {
    std::uint32_t spline_id = 0;
    bool active = false;
    float distance = 0.0f;
    Point3 position{};
    float yaw = 0.0f;
    bool mapped = false;
};

// Bounded bridge from verified spline identifiers to a route-facing marker.
// The numeric spline-to-world mapping is not public in the PC data, so this
// runtime uses a stable route position until a world-instance converter is
// available. Keeping that approximation here makes replacing it data-only.
class EventBarrierRuntime {
public:
    bool bind(const EventBarrierDescriptor& descriptor,
              const RaceRoute& route);
    void clear();

    bool bound() const { return route_ != nullptr; }
    std::size_t count() const { return count_; }
    std::size_t active_count() const;
    std::size_t mapped_count() const;
    const EventBarrierMarker* marker(std::size_t index) const;
    bool provisional() const { return provisional_; }

private:
    static std::uint32_t mix(std::uint32_t value);
    static void sort(EventBarrierMarker* markers, std::size_t count);

    const RaceRoute* route_ = nullptr;
    EventBarrierMarker markers[kEventBarrierCapacity]{};
    std::size_t count_ = 0;
    bool provisional_ = false;
};

} // namespace nfsmw::drive
