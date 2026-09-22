#include "nfsmw/drive/pursuit_runtime.hpp"

#include <algorithm>
#include <cmath>

namespace nfsmw::drive {
namespace {

bool finite_point(const Point3& point) {
    return std::isfinite(point.x) && std::isfinite(point.y) &&
           std::isfinite(point.z);
}

} // namespace

PursuitRuntime::PursuitRuntime(PoliceUnit* units, std::size_t capacity,
                               const TrafficGraph* graph,
                               VehicleTuning tuning, PursuitConfig config)
    : units_(units), capacity_(capacity), graph_(graph), simulator_(tuning),
      config_(config) {
    if (config_.spawn_interval <= 0.0f) config_.spawn_interval = 2.5f;
    if (config_.min_spawn_distance < 0.0f) config_.min_spawn_distance = 0.0f;
    if (config_.max_spawn_distance <= config_.min_spawn_distance) {
        config_.max_spawn_distance = config_.min_spawn_distance + 1.0f;
    }
    if (config_.despawn_distance <= config_.max_spawn_distance) {
        config_.despawn_distance = config_.max_spawn_distance + 20.0f;
    }
    if (config_.escape_distance <= 0.0f) config_.escape_distance = 90.0f;
    if (config_.catch_distance <= 0.0f) config_.catch_distance = 3.2f;
    if (config_.bust_speed < 0.0f) config_.bust_speed = 3.0f;
    if (config_.bust_time <= 0.0f) config_.bust_time = 2.5f;
    if (config_.cooldown_time <= 0.0f) config_.cooldown_time = 6.0f;
    if (config_.max_unit_speed <= 1.0f) config_.max_unit_speed = 38.0f;
    if (config_.max_route_hops == 0u) config_.max_route_hops = 1u;
    if (config_.max_candidates == 0u) config_.max_candidates = 1u;
    clear();
}

float PursuitRuntime::clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

float PursuitRuntime::distance_xy(const Point3& left, const Point3& right) {
    return std::hypot(left.x - right.x, left.y - right.y);
}

void PursuitRuntime::clear_units() {
    if (units_ != nullptr) {
        for (std::size_t index = 0; index < capacity_; ++index) {
            units_[index] = {};
        }
    }
    active_count_ = 0;
    state_.active_units = 0;
}

void PursuitRuntime::clear() {
    clear_units();
    state_ = {};
    seed_ = 0;
    spawn_timer_ = 0.0f;
    lost_timer_ = 0.0f;
}

bool PursuitRuntime::start(const VehicleState& player, std::uint32_t seed,
                           float initial_heat) {
    clear();
    if (units_ == nullptr || capacity_ == 0u || graph_ == nullptr ||
        !graph_->loaded() || !finite_point(player.position) ||
        !std::isfinite(player.yaw) || !std::isfinite(initial_heat)) {
        return false;
    }
    seed_ = seed == 0u ? 0x50525354u : seed;
    state_.heat = clamp(initial_heat, 1.0f, 5.0f);
    state_.status = PursuitStatus::Searching;
    spawn_timer_ = config_.spawn_interval;
    lost_timer_ = 0.0f;
    state_.cooldown = 0.0f;
    return true;
}

void PursuitRuntime::stop() {
    clear_units();
    state_.status = PursuitStatus::Inactive;
    state_.heat = 0.0f;
    state_.bust_progress = 0.0f;
    state_.cooldown = 0.0f;
    spawn_timer_ = 0.0f;
    lost_timer_ = 0.0f;
}

void PursuitRuntime::raise_heat(float amount) {
    if (!std::isfinite(amount) || amount <= 0.0f ||
        state_.status == PursuitStatus::Inactive ||
        state_.status == PursuitStatus::Busted ||
        state_.status == PursuitStatus::Escaped) {
        return;
    }
    state_.heat = clamp(state_.heat + amount, 1.0f, 5.0f);
    lost_timer_ = 0.0f;
    state_.cooldown = lost_timer_;
    if (state_.status == PursuitStatus::Searching ||
        state_.status == PursuitStatus::Escaped) {
        state_.status = PursuitStatus::Engaged;
    }
}

bool PursuitRuntime::spawn_auto(const VehicleState& player,
                                GroundQuery ground, void* ground_context) {
    if (units_ == nullptr || graph_ == nullptr || !graph_->loaded() ||
        graph_->road_count() == 0u) {
        return false;
    }
    PoliceUnit* target = nullptr;
    for (std::size_t index = 0; index < capacity_; ++index) {
        if (!units_[index].active) {
            target = &units_[index];
            break;
        }
    }
    if (target == nullptr) return false;

    seed_ = seed_ * 1664525u + 1013904223u;
    const std::size_t count = graph_->road_count();
    const std::size_t start = static_cast<std::size_t>(seed_ % count);
    const std::size_t candidates = std::min<std::size_t>(
        count, static_cast<std::size_t>(config_.max_candidates));
    for (unsigned pass = 0; pass < 2u; ++pass) {
        for (std::size_t offset = 0; offset < candidates; ++offset) {
            const std::size_t road_index = (start + offset) % count;
            const TrafficRoad* road = graph_->road(road_index);
            if (road == nullptr) continue;
            Point3 position{};
            float yaw = 0.0f;
            if (!graph_->sample(road_index, 0.5f, 0.0f, position, &yaw)) {
                continue;
            }
            const float dx = position.x - player.position.x;
            const float dy = position.y - player.position.y;
            const float distance = std::hypot(dx, dy);
            if (!std::isfinite(distance) ||
                distance < config_.min_spawn_distance ||
                distance > config_.max_spawn_distance ||
                std::fabs(position.z - player.position.z) > 8.0f) {
                continue;
            }
            const float forward = dx * std::sin(player.yaw) +
                                  dy * std::cos(player.yaw);
            // The first pass puts police behind the player, making the chase
            // readable; the second pass is the deterministic graph fallback.
            if (pass == 0u && forward > 0.0f) continue;
            bool clear = true;
            for (std::size_t index = 0; index < capacity_; ++index) {
                if (units_[index].active &&
                    distance_xy(position, units_[index].vehicle.position) <
                        14.0f) {
                    clear = false;
                    break;
                }
            }
            if (!clear) continue;
            if (ground != nullptr) {
                float ground_z = position.z;
                if (!ground(ground_context, position.x, position.y,
                            position.z, &ground_z) ||
                    !std::isfinite(ground_z) ||
                    std::fabs(ground_z - position.z) > 1.5f) {
                    continue;
                }
                position.z = ground_z;
            }
            *target = {};
            target->active = true;
            target->model = 0;
            target->road_index = road_index;
            target->road_amount = 0.5f;
            target->target_speed = clamp(
                std::fmax(18.0f, std::fabs(player.speed) + 7.0f),
                12.0f, config_.max_unit_speed);
            target->vehicle.position = position;
            target->vehicle.yaw = yaw;
            target->vehicle.speed = target->target_speed;
            target->vehicle.rpm = 1200.0f;
            target->vehicle.gear = 2;
            ++active_count_;
            state_.active_units = active_count_;
            state_.status = PursuitStatus::Engaged;
            return true;
        }
    }
    return false;
}

bool PursuitRuntime::advance_route(PoliceUnit& unit, float distance) {
    if (graph_ == nullptr || !std::isfinite(distance) || distance < 0.0f) {
        return false;
    }
    unsigned hops = 0u;
    while (distance > 0.0f) {
        const TrafficRoad* road = graph_->road(unit.road_index);
        if (road == nullptr) return false;
        const float length = distance_xy(road->start, road->end);
        if (!std::isfinite(length) || length < 0.05f) return false;
        const float remaining = (1.0f - unit.road_amount) * length;
        if (distance < remaining) {
            unit.road_amount += distance / length;
            return true;
        }
        distance -= remaining;
        const std::uint32_t next = graph_->next_index(unit.road_index);
        if (next == kNoTrafficRoad || graph_->road(next) == nullptr ||
            ++hops > config_.max_route_hops) {
            return false;
        }
        unit.road_index = static_cast<std::size_t>(next);
        unit.road_amount = 0.0f;
    }
    return true;
}

void PursuitRuntime::resolve_contacts(VehicleState& player,
                                     GroundQuery ground,
                                     void* ground_context) {
    for (std::size_t index = 0; index < capacity_; ++index) {
        PoliceUnit& unit = units_[index];
        if (!unit.active) continue;
        VehicleContactConfig contact = config_.contact;
        contact.collision_radius = config_.catch_distance;
        resolve_vehicle_contact(unit.vehicle, player, contact, ground,
                                ground_context);
    }
}

void PursuitRuntime::update(VehicleState& player, float dt,
                            GroundQuery ground, void* ground_context) {
    if (state_.status == PursuitStatus::Inactive ||
        state_.status == PursuitStatus::Busted ||
        state_.status == PursuitStatus::Escaped ||
        !std::isfinite(dt) || dt <= 0.0f || dt > 0.25f ||
        graph_ == nullptr || !graph_->loaded()) {
        return;
    }
    state_.elapsed += dt;
    spawn_timer_ += dt;
    const std::size_t desired = std::min<std::size_t>(
        capacity_, 1u + static_cast<std::size_t>(state_.heat));
    if (active_count_ < desired && spawn_timer_ >= config_.spawn_interval) {
        if (spawn_auto(player, ground, ground_context)) {
            spawn_timer_ = 0.0f;
        }
    }
    bool close_unit = false;
    bool visible_unit = false;
    for (std::size_t index = 0; index < capacity_; ++index) {
        PoliceUnit& unit = units_[index];
        if (!unit.active) continue;
        const float distance = distance_xy(unit.vehicle.position,
                                           player.position);
        if (!std::isfinite(distance) || distance > config_.despawn_distance) {
            unit = {};
            --active_count_;
            continue;
        }
        if (distance < config_.catch_distance) close_unit = true;
        if (distance < config_.escape_distance) visible_unit = true;
        Point3 target{};
        float target_yaw = unit.vehicle.yaw;
        if (!graph_->sample(unit.road_index, 1.0f, unit.lane_offset,
                            target, &target_yaw)) {
            unit = {};
            --active_count_;
            continue;
        }
        // A bounded look-ahead keeps police on the road while steering them
        // toward the player's current position at junctions.
        const float player_dx = player.position.x - unit.vehicle.position.x;
        const float player_dy = player.position.y - unit.vehicle.position.y;
        const float road_dx = target.x - unit.vehicle.position.x;
        const float road_dy = target.y - unit.vehicle.position.y;
        const float target_dx = road_dx * 0.55f + player_dx * 0.45f;
        const float target_dy = road_dy * 0.55f + player_dy * 0.45f;
        const float side = target_dx * std::cos(unit.vehicle.yaw) -
                           target_dy * std::sin(unit.vehicle.yaw);
        const float forward = target_dx * std::sin(unit.vehicle.yaw) +
                              target_dy * std::cos(unit.vehicle.yaw);
        const float heading = std::atan2(side, std::fmax(1.0f, forward));
        const float steering = clamp(heading * 1.9f, -1.0f, 1.0f);
        const float error = unit.target_speed - unit.vehicle.speed;
        const VehicleInput input{
            clamp(0.5f + error * 0.35f, 0.0f, 1.0f),
            clamp(-error * 0.25f, 0.0f, 1.0f), steering, false, false};
        const VehicleStepResult result = simulator_.step(
            unit.vehicle, input, dt, ground, ground_context);
        if (result.status != VehicleStepStatus::Advanced ||
            !advance_route(unit, std::fmax(0.0f, result.signed_distance))) {
            unit = {};
            --active_count_;
        }
    }
    state_.active_units = active_count_;
    if (active_count_ != 0u && visible_unit) {
        state_.status = PursuitStatus::Engaged;
        lost_timer_ = 0.0f;
        state_.cooldown = lost_timer_;
    }
    if (close_unit && std::fabs(player.speed) <= config_.bust_speed) {
        state_.bust_progress += dt;
    } else {
        state_.bust_progress = std::fmax(0.0f,
                                         state_.bust_progress - dt * 0.75f);
    }
    if (state_.bust_progress >= config_.bust_time) {
        state_.status = PursuitStatus::Busted;
        clear_units();
        return;
    }
    if (!visible_unit && active_count_ != 0u) {
        lost_timer_ += dt;
        state_.cooldown = lost_timer_;
        if (lost_timer_ >= config_.cooldown_time) {
            state_.status = PursuitStatus::Escaped;
            clear_units();
            return;
        }
    }
    resolve_contacts(player, ground, ground_context);
}

const PoliceUnit* PursuitRuntime::unit(std::size_t index) const {
    return units_ != nullptr && index < capacity_ && units_[index].active
        ? &units_[index] : nullptr;
}

} // namespace nfsmw::drive
