#pragma once

#include "nfsmw/drive/vehicle_simulation.hpp"

#include <cstdint>

namespace nfsmw::drive {

struct VehicleContactConfig {
    float body_half_length = 1.1f;
    float collision_radius = 1.7f;
    float vertical_tolerance = 1.5f;
    float restitution = 0.54f;
    float max_forward_speed = 72.0f;
    float max_lateral_speed = 12.0f;
};

struct VehicleContactResult {
    bool collided = false;
    std::uint32_t contacts = 0;
    float impulse = 0.0f;
};

// Resolves the bounded two-circle body approximation used by the reference
// drive model. Both vehicles are updated symmetrically, while the optional
// ground callback keeps a pushed vehicle attached to streamed world tiles.
VehicleContactResult resolve_vehicle_contact(
    VehicleState& first, VehicleState& second,
    VehicleContactConfig config = {}, GroundQuery ground = nullptr,
    void* ground_context = nullptr);

} // namespace nfsmw::drive
