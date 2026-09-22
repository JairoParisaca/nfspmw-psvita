#pragma once

#include "nfsmw/drive/race_route.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

enum class RaceStatus : std::uint8_t {
    Idle,
    Running,
    Finished,
    GroundMissing,
};

struct RaceRuntimeConfig {
    unsigned laps = 1;
};

struct RaceRuntimeState {
    VehicleState vehicle{};
    float route_distance = 0.0f;
    float elapsed_seconds = 0.0f;
    unsigned lap = 0;
    std::size_t next_gate_index = 0;
    RaceStatus status = RaceStatus::Idle;
};

// Connects the bounded route reader and fixed-step vehicle model without
// depending on WorldRuntime or a renderer. The application supplies the
// ground callback, so the same race state can run on host, Vita3K, or a
// future collision backend.
class RaceRuntime {
public:
    explicit RaceRuntime(VehicleTuning tuning = {},
                         RaceRuntimeConfig config = {})
        : simulator_(tuning), config_(config) {}

    bool start(const RaceRoute& route, VehicleState initial = {});
    void reset();

    VehicleStepResult update(VehicleInput input, float dt,
                             GroundQuery ground = nullptr,
                             void* ground_context = nullptr);

    RaceRuntimeState& state() { return state_; }
    const RaceRuntimeState& state() const { return state_; }
    // Keeps route progress consistent when a later world-contact pass
    // shortens the simulator's requested displacement.
    void correct_route_distance(float delta) {
        state_.route_distance += delta;
        if (state_.route_distance < 0.0f) {
            state_.route_distance = 0.0f;
        }
    }
    const RaceRoute* route() const { return route_; }
    const RaceGate* next_gate() const;

private:
    void advance_gates();

    const RaceRoute* route_ = nullptr;
    VehicleSimulator simulator_;
    RaceRuntimeConfig config_{};
    RaceRuntimeState state_{};
};

} // namespace nfsmw::drive
