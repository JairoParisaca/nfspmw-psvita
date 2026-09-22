#pragma once

#include "nfsmw/drive/traffic_graph.hpp"
#include "nfsmw/drive/vehicle_contact.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

struct TrafficAgent {
    bool active = false;
    unsigned model = 0;
    std::size_t road_index = 0;
    float road_amount = 0.0f;
    float lane_offset = 1.4f;
    float cruise_speed = 9.0f;
    float steering = 0.0f;
    VehicleState vehicle{};
};

struct TrafficSimulationConfig {
    float despawn_distance = 180.0f;
    float collision_distance = 1.7f;
    unsigned max_route_hops = 8;
    VehicleContactConfig contact{};
};

struct TrafficSpawnConfig {
    float min_distance = 60.0f;
    float max_distance = 160.0f;
    float max_vertical_delta = 8.0f;
    float clearance = 20.0f;
    float lane_offset = 1.4f;
    float speed = 9.0f;
    unsigned max_candidates = 512;
};

// Deterministic, bounded NPC motion. Agents and graph storage belong to the
// caller, so free-roam and race screens can choose their own memory budget.
// The controller follows NFTR links but delegates movement and ground checks
// to the same VehicleSimulator as the player.
class TrafficSimulation {
public:
    TrafficSimulation(TrafficAgent* agents, std::size_t capacity,
                       const TrafficGraph* graph,
                       VehicleTuning tuning = {},
                       TrafficSimulationConfig config = {});

    void clear();
    bool spawn(std::size_t road_index, float amount, float lane_offset,
               float speed, unsigned model = 0);
    bool spawn_auto(const VehicleState& player, std::uint32_t& seed,
                    TrafficSpawnConfig config = {}, unsigned model = 0,
                    GroundQuery ground = nullptr,
                    void* ground_context = nullptr);
    void update(VehicleState& player, float dt,
                GroundQuery ground = nullptr, void* ground_context = nullptr);
    void update(const VehicleState& player, float dt,
                GroundQuery ground = nullptr, void* ground_context = nullptr) {
        VehicleState copy = player;
        update(copy, dt, ground, ground_context);
    }

    std::size_t active_count() const { return active_count_; }
    const TrafficAgent* agent(std::size_t index) const;

private:
    static float clamp(float value, float low, float high);
    static float distance_xy(const Point3& left, const Point3& right);
    bool advance_route(TrafficAgent& agent, float distance);
    void resolve_contacts(VehicleState& player, GroundQuery ground,
                          void* ground_context);

    TrafficAgent* agents_ = nullptr;
    std::size_t capacity_ = 0;
    const TrafficGraph* graph_ = nullptr;
    VehicleSimulator simulator_;
    TrafficSimulationConfig config_{};
    std::size_t active_count_ = 0;
};

} // namespace nfsmw::drive
