#include "nfsmw/drive/event_barrier_runtime.hpp"

#include <cmath>

namespace nfsmw::drive {
namespace {

bool finite(float value) { return std::isfinite(value); }

} // namespace

std::uint32_t EventBarrierRuntime::mix(std::uint32_t value) {
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    return value ^ (value >> 16u);
}

void EventBarrierRuntime::sort(EventBarrierMarker* values, std::size_t count) {
    if (values == nullptr) {
        return;
    }
    for (std::size_t index = 1; index < count; ++index) {
        EventBarrierMarker value = values[index];
        std::size_t cursor = index;
        while (cursor != 0u && values[cursor - 1u].distance > value.distance) {
            values[cursor] = values[cursor - 1u];
            --cursor;
        }
        values[cursor] = value;
    }
}

void EventBarrierRuntime::clear() {
    route_ = nullptr;
    count_ = 0;
    provisional_ = false;
    for (auto& marker : markers) {
        marker = {};
    }
}

bool EventBarrierRuntime::bind(const EventBarrierDescriptor& descriptor,
                               const RaceRoute& route) {
    clear();
    if (!route.loaded() || !finite(route.total_length()) ||
        route.total_length() < 100.0f || descriptor.count == 0u ||
        descriptor.count > kEventBarrierCapacity) {
        return false;
    }
    route_ = &route;
    count_ = descriptor.count;
    provisional_ = false;
    const float total = route.total_length();
    for (std::size_t index = 0; index < count_; ++index) {
        const std::uint32_t spline_id = descriptor.spline_ids[index];
        float fraction = 0.0f;
        if (descriptor.mapped[index] != 0u) {
            fraction = descriptor.route_fraction[index];
            if (!finite(fraction) || fraction < 0.0f || fraction > 1.0f) {
                clear();
                return false;
            }
        } else {
            const std::uint32_t seed = mix(spline_id ^
                static_cast<std::uint32_t>(index * 0x9e3779b9u));
            // Leave a short launch/finish margin and distribute each source
            // ID reproducibly when no world-instance map is installed.
            fraction = 0.12f +
                static_cast<float>(seed % 7200u) / 10000.0f;
            provisional_ = true;
        }
        const float distance = total * fraction;
        float yaw = 0.0f;
        Point3 position{};
        if (!route.sample(distance, position, &yaw) ||
            !finite(position.x) || !finite(position.y) ||
            !finite(position.z) || !finite(yaw)) {
            clear();
            return false;
        }
        markers[index] = {spline_id, descriptor.active[index] != 0u,
                          distance, position, yaw,
                          descriptor.mapped[index] != 0u};
    }
    sort(markers, count_);
    return true;
}

std::size_t EventBarrierRuntime::active_count() const {
    std::size_t active = 0;
    for (std::size_t index = 0; index < count_; ++index) {
        active += markers[index].active ? 1u : 0u;
    }
    return active;
}

std::size_t EventBarrierRuntime::mapped_count() const {
    std::size_t mapped = 0;
    for (std::size_t index = 0; index < count_; ++index) {
        mapped += markers[index].mapped ? 1u : 0u;
    }
    return mapped;
}

const EventBarrierMarker* EventBarrierRuntime::marker(
    std::size_t index) const {
    return bound() && index < count_ ? &markers[index] : nullptr;
}

} // namespace nfsmw::drive
