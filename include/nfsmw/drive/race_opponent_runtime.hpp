#pragma once

#include "nfsmw/drive/race_route.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

enum class RaceOpponentStatus : std::uint8_t {
    Inactive,
    Running,
    Finished,
    GroundMissing,
};

struct RaceOpponentConfig {
    float max_speed = 36.0f;
    float min_speed = 8.0f;
    float lookahead = 8.0f;
    float steering_gain = 2.4f;
    float stuck_threshold = 2.5f;
    float reverse_duration = 1.4f;
    float recovery_cooldown = 2.5f;
    // Optional source tuning from gameplay.bin. Values are bounded at load
    // time and remain zero when an older catalog has no NFP1 sidecar.
    float source_catchup_derivative = 0.0f;
    float source_catchup_integral = 0.0f;
    // Fixed-grid placement offsets. They are applied to NFR1's authored
    // opponent start and lateral lane, keeping the single-rival API intact.
    float start_distance_offset = 0.0f;
    float start_lateral_offset = 0.0f;
    unsigned laps = 1;
    unsigned max_curve_samples = 6;
};

struct RaceOpponentState {
    VehicleState vehicle{};
    float route_distance = 0.0f;
    float target_speed = 0.0f;
    float stuck_time = 0.0f;
    float reverse_time = 0.0f;
    float recovery_cooldown = 0.0f;
    unsigned lap = 0;
    unsigned recoveries = 0;
    RaceOpponentStatus status = RaceOpponentStatus::Inactive;
};

// Fixed-size rival controller for NFR1 routes. It follows the same vehicle
// integrator as the player, uses a bounded look-ahead for curves, yields when
// the player is directly ahead and reverses briefly when its actual movement
// stalls. The route and all state remain caller-independent and allocation
// free, so the controller can run unchanged on host, Vita3K and Vita.
class RaceOpponentRuntime {
public:
    explicit RaceOpponentRuntime(VehicleTuning tuning = {},
                                 RaceOpponentConfig config = {});

    void set_config(RaceOpponentConfig config);
    bool start(const RaceRoute& route);
    void stop();
    void update(const VehicleState& player, float player_distance, float dt,
                GroundQuery ground = nullptr, void* ground_context = nullptr);

    const RaceOpponentState& state() const { return state_; }
    bool active() const { return state_.status == RaceOpponentStatus::Running; }
    const RaceRoute* route() const { return route_; }

private:
    static float clamp(float value, float low, float high);
    static float distance_xy(const Point3& left, const Point3& right);
    static float angle_delta(float from, float to);
    bool sample(float distance, Point3& position, float* yaw = nullptr) const;

    const RaceRoute* route_ = nullptr;
    VehicleSimulator simulator_;
    RaceOpponentConfig config_{};
    RaceOpponentState state_{};
    Point3 anchor_{};
};

} // namespace nfsmw::drive
