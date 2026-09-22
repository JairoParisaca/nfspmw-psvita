#pragma once

#include "nfsmw/drive/traffic_graph.hpp"
#include "nfsmw/drive/vehicle_contact.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

enum class PursuitStatus : std::uint8_t {
    Inactive,
    Searching,
    Engaged,
    Busted,
    Escaped,
};

struct PoliceUnit {
    bool active = false;
    unsigned model = 0;
    std::size_t road_index = 0;
    float road_amount = 0.0f;
    float lane_offset = 0.0f;
    float target_speed = 0.0f;
    VehicleState vehicle{};
};

struct PursuitConfig {
    float spawn_interval = 2.5f;
    float min_spawn_distance = 45.0f;
    float max_spawn_distance = 120.0f;
    float despawn_distance = 220.0f;
    float escape_distance = 90.0f;
    float catch_distance = 3.2f;
    float bust_speed = 3.0f;
    float bust_time = 2.5f;
    float cooldown_time = 6.0f;
    float max_unit_speed = 38.0f;
    unsigned max_route_hops = 12;
    unsigned max_candidates = 512;
    VehicleContactConfig contact{};
};

struct PursuitState {
    PursuitStatus status = PursuitStatus::Inactive;
    float heat = 0.0f;
    float elapsed = 0.0f;
    float bust_progress = 0.0f;
    float cooldown = 0.0f;
    std::size_t active_units = 0;
};

// Fixed-size pursuit controller. Police units follow the same NFTR graph and
// VehicleSimulator as traffic, while heat, bust and escape timers remain
// independent from RaceRuntime. The application owns every unit and graph
// buffer, so enabling pursuits does not introduce heap work on Vita.
class PursuitRuntime {
public:
    PursuitRuntime(PoliceUnit* units, std::size_t capacity,
                   const TrafficGraph* graph, VehicleTuning tuning = {},
                   PursuitConfig config = {});

    void clear();
    bool start(const VehicleState& player, std::uint32_t seed,
               float initial_heat = 1.0f);
    void stop();
    void raise_heat(float amount);
    void update(VehicleState& player, float dt,
                GroundQuery ground = nullptr, void* ground_context = nullptr);

    const PursuitState& state() const { return state_; }
    std::size_t active_count() const { return active_count_; }
    const PoliceUnit* unit(std::size_t index) const;

private:
    static float clamp(float value, float low, float high);
    static float distance_xy(const Point3& left, const Point3& right);
    bool spawn_auto(const VehicleState& player, GroundQuery ground,
                    void* ground_context);
    bool advance_route(PoliceUnit& unit, float distance);
    void resolve_contacts(VehicleState& player, GroundQuery ground,
                          void* ground_context);
    void clear_units();

    PoliceUnit* units_ = nullptr;
    std::size_t capacity_ = 0;
    const TrafficGraph* graph_ = nullptr;
    VehicleSimulator simulator_;
    PursuitConfig config_{};
    PursuitState state_{};
    std::uint32_t seed_ = 0;
    std::size_t active_count_ = 0;
    float spawn_timer_ = 0.0f;
    float lost_timer_ = 0.0f;
};

} // namespace nfsmw::drive
