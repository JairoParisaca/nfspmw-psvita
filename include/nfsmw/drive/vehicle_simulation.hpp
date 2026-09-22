#pragma once

#include <cstdint>

namespace nfsmw::drive {

struct Point3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct VehicleInput {
    float throttle = 0.0f;
    float brake = 0.0f;
    float steering = 0.0f;
    bool handbrake = false;
    bool nitro = false;
};

struct VehicleTuning {
    float max_forward_speed = 72.0f;
    float max_reverse_speed = 5.0f;
    float engine_acceleration = 9.0f;
    float nitro_acceleration = 12.0f;
    float linear_drag = 0.10f;
    float quadratic_drag = 0.0025f;
    float brake_acceleration = 14.0f;
    float reverse_brake_acceleration = 4.0f;
    float steering_response = 7.0f;
    float steering_limit = 0.45f;
    float handbrake_steering_limit = 0.65f;
    float grip = 9.0f;
    float handbrake_grip = 1.5f;
};

struct VehicleState {
    Point3 position{};
    float yaw = 0.0f;
    float speed = 0.0f;
    float lateral_speed = 0.0f;
    float yaw_rate = 0.0f;
    float wheel_steer = 0.0f;
    float braking = 0.0f;
    float acceleration = 0.0f;
    float lean = 0.0f;
    float pitch = 0.0f;
    float lean_velocity = 0.0f;
    float pitch_velocity = 0.0f;
    float nitro = 1.0f;
    float rpm = 900.0f;
    int gear = 1;
    float damage[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

using GroundQuery = bool (*)(void* context, float x, float y,
                             float previous_z, float* z);

enum class VehicleStepStatus : std::uint8_t {
    Advanced,
    GroundMissing,
    InvalidInput,
};

struct VehicleStepResult {
    VehicleStepStatus status = VehicleStepStatus::InvalidInput;
    unsigned substeps = 0;
    float distance = 0.0f;
    float signed_distance = 0.0f;
    bool boosting = false;
};

// Deterministic fixed-substep integration. It only needs a ground callback,
// so the same handling runs in host tests, Vita3K and a future collision
// provider backed by streamed world tiles.
class VehicleSimulator {
public:
    explicit VehicleSimulator(VehicleTuning tuning = {}) : tuning_(tuning) {}

    VehicleStepResult step(VehicleState& state, VehicleInput input, float dt,
                           GroundQuery ground = nullptr,
                           void* ground_context = nullptr) const;

    const VehicleTuning& tuning() const { return tuning_; }

private:
    static bool finite_state(const VehicleState& state);
    static bool finite_input(const VehicleInput& input);
    static float clamp(float value, float low, float high);
    VehicleTuning tuning_{};
};

} // namespace nfsmw::drive
