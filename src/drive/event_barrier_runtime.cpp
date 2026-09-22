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
    provisional_ = true;
    const float total = route.total_length();
    for (std::size_t index = 0; index < count_; ++index) {
        const std::uint32_t spline_id = descriptor.spline_ids[index];
        const std::uint32_t seed = mix(spline_id ^
            static_cast<std::uint32_t>(index * 0x9e3779b9u));
        // Leave a short launch/finish margin and distribute each source ID
        // reproducibly. The later world converter can replace only distance.
        const float fraction = 0.12f +
            static_cast<float>(seed % 7200u) / 10000.0f;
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
                          distance, position, yaw};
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

const EventBarrierMarker* EventBarrierRuntime::marker(
    std::size_t index) const {
    return bound() && index < count_ ? &markers[index] : nullptr;
}

} // namespace nfsmw::drive
