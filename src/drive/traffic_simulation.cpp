#include "nfsmw/drive/traffic_simulation.hpp"

#include <algorithm>
#include <cmath>

namespace nfsmw::drive {

TrafficSimulation::TrafficSimulation(TrafficAgent* agents,
                                     std::size_t capacity,
                                     const TrafficGraph* graph,
                                     VehicleTuning tuning,
                                     TrafficSimulationConfig config)
    : agents_(agents), capacity_(capacity), graph_(graph),
      simulator_(tuning), config_(config) {
    if (agents_ != nullptr) {
        for (std::size_t i = 0; i < capacity_; ++i) {
            agents_[i] = {};
        }
    }
    if (config_.despawn_distance <= 0.0f) {
        config_.despawn_distance = 180.0f;
    }
    if (config_.collision_distance <= 0.0f) {
        config_.collision_distance = 1.7f;
    }
    if (config_.max_route_hops == 0) {
        config_.max_route_hops = 1;
    }
}

void TrafficSimulation::clear() {
    if (agents_ != nullptr) {
        for (std::size_t i = 0; i < capacity_; ++i) {
            agents_[i] = {};
        }
    }
    active_count_ = 0;
}

float TrafficSimulation::clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

float TrafficSimulation::distance_xy(const Point3& left, const Point3& right) {
    return std::hypot(left.x - right.x, left.y - right.y);
}

bool TrafficSimulation::spawn(std::size_t road_index, float amount,
                              float lane_offset, float speed,
                              unsigned model) {
    if (agents_ == nullptr || graph_ == nullptr || !graph_->loaded() ||
        graph_->road(road_index) == nullptr || !std::isfinite(amount) ||
        !std::isfinite(lane_offset) || !std::isfinite(speed) || speed < 0.0f) {
        return false;
    }
    TrafficAgent* target = nullptr;
    for (std::size_t i = 0; i < capacity_; ++i) {
        if (!agents_[i].active) {
            target = &agents_[i];
            break;
        }
    }
    if (target == nullptr) {
        return false;
    }
    amount = clamp(amount, 0.0f, 1.0f);
    Point3 position{};
    float yaw = 0.0f;
    if (!graph_->sample(road_index, amount, lane_offset, position, &yaw)) {
        return false;
    }
    *target = {};
    target->active = true;
    target->model = model;
    target->road_index = road_index;
    target->road_amount = amount;
    target->lane_offset = lane_offset;
    target->cruise_speed = clamp(speed, 1.0f, 72.0f);
    target->vehicle.position = position;
    target->vehicle.yaw = yaw;
    target->vehicle.speed = clamp(speed, 0.0f, 72.0f);
    target->vehicle.nitro = 0.0f;
    target->vehicle.rpm = 900.0f;
    target->vehicle.gear = 1;
    ++active_count_;
    return true;
}

bool TrafficSimulation::spawn_auto(const VehicleState& player,
                                   std::uint32_t& seed,
                                   TrafficSpawnConfig config, unsigned model,
                                   GroundQuery ground, void* ground_context) {
    if (agents_ == nullptr || graph_ == nullptr || !graph_->loaded() ||
        !std::isfinite(player.position.x) ||
        !std::isfinite(player.position.y) ||
        !std::isfinite(player.position.z) ||
        !std::isfinite(player.yaw) || !std::isfinite(config.min_distance) ||
        !std::isfinite(config.max_distance) ||
        !std::isfinite(config.max_vertical_delta) ||
        !std::isfinite(config.clearance) || !std::isfinite(config.lane_offset) ||
        !std::isfinite(config.speed) || config.min_distance < 0.0f ||
        config.max_distance <= config.min_distance ||
        config.max_vertical_delta < 0.0f || config.clearance < 0.0f ||
        config.speed < 0.0f || config.max_candidates == 0 ||
        graph_->road_count() == 0) {
        return false;
    }
    bool free_slot = false;
    std::size_t free_slot_index = 0;
    for (std::size_t i = 0; i < capacity_; ++i) {
        if (!agents_[i].active) {
            free_slot = true;
            free_slot_index = i;
            break;
        }
    }
    if (!free_slot) {
        return false;
    }

    // LCG parameters match the reference's deterministic Vita-friendly
    // selection while keeping the seed owned by the application.
    seed = seed * 1664525u + 1013904223u;
    const std::size_t count = graph_->road_count();
    const std::size_t start = static_cast<std::size_t>(seed % count);
    const std::size_t candidates = std::min<std::size_t>(
        count, static_cast<std::size_t>(config.max_candidates));
    // Prefer candidates in the player's forward hemisphere so Quick Race
    // presents traffic immediately. A second pass preserves the old
    // deterministic fallback when the local road graph has no forward lane.
    for (unsigned direction_pass = 0; direction_pass < 2; ++direction_pass) {
        for (std::size_t offset = 0; offset < candidates; ++offset) {
            const std::size_t index = (start + offset) % count;
            const TrafficRoad* road = graph_->road(index);
            if (road == nullptr || graph_->next_index(index) == kNoTrafficRoad) {
                continue;
            }
            Point3 position{};
            if (!graph_->sample(index, 0.5f, config.lane_offset, position)) {
                continue;
            }
            const float dx = position.x - player.position.x;
            const float dy = position.y - player.position.y;
            const float distance = std::hypot(dx, dy);
            if (!std::isfinite(distance) || distance < config.min_distance ||
                distance > config.max_distance ||
                std::fabs(position.z - player.position.z) >
                    config.max_vertical_delta) {
                continue;
            }
            const float forward = dx * std::sin(player.yaw) +
                                  dy * std::cos(player.yaw);
            if (direction_pass == 0 && forward < 0.0f) {
                continue;
            }
            bool clear = true;
            for (std::size_t i = 0; i < capacity_; ++i) {
                if (agents_[i].active &&
                    distance_xy(position, agents_[i].vehicle.position) <
                        config.clearance) {
                    clear = false;
                    break;
                }
            }
            if (!clear) {
                continue;
            }
            if (ground != nullptr) {
                float z = position.z;
                if (!ground(ground_context, position.x, position.y, position.z,
                            &z) || !std::isfinite(z) ||
                    std::fabs(z - position.z) > 1.5f) {
                    continue;
                }
                position.z = z;
            }
            if (!spawn(index, 0.5f, config.lane_offset, config.speed, model)) {
                return false;
            }
            agents_[free_slot_index].vehicle.position.z = position.z;
            return true;
        }
    }
    return false;
}

bool TrafficSimulation::advance_route(TrafficAgent& agent, float distance) {
    if (graph_ == nullptr || !std::isfinite(distance) || distance < 0.0f) {
        return false;
    }
    unsigned hops = 0;
    while (distance > 0.0f && agent.active) {
        const TrafficRoad* road = graph_->road(agent.road_index);
        if (road == nullptr) {
            return false;
        }
        const float length = distance_xy(road->start, road->end);
        if (!std::isfinite(length) || length < 0.05f) {
            return false;
        }
        const float remaining = (1.0f - agent.road_amount) * length;
        if (distance < remaining) {
            agent.road_amount += distance / length;
            return true;
        }
        distance -= remaining;
        const std::uint32_t next_index = graph_->next_index(agent.road_index);
        if (next_index == kNoTrafficRoad ||
            graph_->road(next_index) == nullptr ||
            ++hops > config_.max_route_hops) {
            return false;
        }
        agent.road_index = static_cast<std::size_t>(next_index);
        agent.road_amount = 0.0f;
    }
    return true;
}

void TrafficSimulation::resolve_contacts(VehicleState& player,
                                         GroundQuery ground,
                                         void* ground_context) {
    if (agents_ == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < capacity_; ++i) {
        TrafficAgent& agent = agents_[i];
        if (!agent.active) {
            continue;
        }
        VehicleContactConfig contact = config_.contact;
        contact.collision_radius = config_.collision_distance;
        resolve_vehicle_contact(agent.vehicle, player, contact, ground,
                                ground_context);
        for (std::size_t j = 0; j < i; ++j) {
            TrafficAgent& other = agents_[j];
            if (!other.active) {
                continue;
            }
            resolve_vehicle_contact(agent.vehicle, other.vehicle, contact,
                                    ground, ground_context);
        }
    }
}

void TrafficSimulation::update(VehicleState& player, float dt,
                               GroundQuery ground, void* ground_context) {
    if (agents_ == nullptr || graph_ == nullptr || !graph_->loaded() ||
        !std::isfinite(dt) || dt <= 0.0f || dt > 0.25f) {
        return;
    }
    for (std::size_t i = 0; i < capacity_; ++i) {
        TrafficAgent& agent = agents_[i];
        if (!agent.active) {
            continue;
        }
        const float player_distance = distance_xy(
            agent.vehicle.position, player.position);
        if (!std::isfinite(player_distance) ||
            player_distance > config_.despawn_distance) {
            agent = {};
            --active_count_;
            continue;
        }
        const TrafficRoad* road = graph_->road(agent.road_index);
        if (road == nullptr) {
            agent = {};
            --active_count_;
            continue;
        }
        Point3 target{};
        float target_yaw = agent.vehicle.yaw;
        if (!graph_->sample(agent.road_index, 1.0f, agent.lane_offset,
                            target, &target_yaw)) {
            agent = {};
            --active_count_;
            continue;
        }
        // Follow the next bounded set of road links when a junction or a
        // sharp bend is close. This keeps NPC steering stable at tile edges
        // and mirrors the reference look-ahead controller without allocating
        // a path buffer per vehicle.
        std::size_t lookahead_road = agent.road_index;
        float lookahead_distance = distance_xy(agent.vehicle.position, target);
        for (unsigned hop = 0;
             hop < config_.max_route_hops &&
             lookahead_distance < 8.0f + agent.vehicle.speed * 0.5f; ++hop) {
            const std::uint32_t next_index = graph_->next_index(lookahead_road);
            if (next_index == kNoTrafficRoad ||
                graph_->road(next_index) == nullptr) {
                break;
            }
            const TrafficRoad* next_road = graph_->road(next_index);
            lookahead_distance += distance_xy(next_road->start,
                                               next_road->end);
            lookahead_road = static_cast<std::size_t>(next_index);
            if (!graph_->sample(lookahead_road, 1.0f, agent.lane_offset,
                                target, &target_yaw)) {
                break;
            }
        }
        const float dx = target.x - agent.vehicle.position.x;
        const float dy = target.y - agent.vehicle.position.y;
        const float side = dx * std::cos(agent.vehicle.yaw) -
                           dy * std::sin(agent.vehicle.yaw);
        const float forward = dx * std::sin(agent.vehicle.yaw) +
                              dy * std::cos(agent.vehicle.yaw);
        const float heading = std::atan2(side, std::fmax(1.0f, forward));
        const float steering = clamp(
            heading * (1.0f + std::fabs(agent.vehicle.speed) * 0.035f) / 0.45f,
            -1.0f, 1.0f);
        float target_speed = agent.cruise_speed /
            (1.0f + std::fabs(std::atan2(
                std::sin(target_yaw - agent.vehicle.yaw),
                std::cos(target_yaw - agent.vehicle.yaw))) * 2.0f);
        if (graph_->next_index(lookahead_road) == kNoTrafficRoad) {
            target_speed = std::fmin(
                target_speed,
                std::sqrt(8.0f * std::fmax(0.0f, lookahead_distance - 3.0f)));
        }
        // Keep a speed-dependent stopping gap to the player and other NPCs.
        const auto limit_for_vehicle = [&](const VehicleState& other) {
            const float other_dx = other.position.x - agent.vehicle.position.x;
            const float other_dy = other.position.y - agent.vehicle.position.y;
            const float front = other_dx * std::sin(agent.vehicle.yaw) +
                                other_dy * std::cos(agent.vehicle.yaw);
            const float side = other_dx * std::cos(agent.vehicle.yaw) -
                               other_dy * std::sin(agent.vehicle.yaw);
            if (front > 0.0f &&
                front < 6.0f + agent.vehicle.speed * 1.5f &&
                std::fabs(side) < 2.2f &&
                std::fabs(other.position.z - agent.vehicle.position.z) < 1.5f) {
                target_speed = std::fmin(target_speed,
                                         std::fmax(0.0f, (front - 5.0f) *
                                                       0.6f));
            }
        };
        limit_for_vehicle(player);
        for (std::size_t j = 0; j < i; ++j) {
            if (agents_[j].active) {
                limit_for_vehicle(agents_[j].vehicle);
            }
        }
        for (std::size_t j = i + 1; j < capacity_; ++j) {
            if (agents_[j].active) {
                limit_for_vehicle(agents_[j].vehicle);
            }
        }
        const float error = target_speed - agent.vehicle.speed;
        const VehicleInput input{
            clamp(0.45f + error * 0.4f, 0.0f, 1.0f),
            clamp(-error * 0.3f, 0.0f, 1.0f), steering, false, false};
        const VehicleStepResult result = simulator_.step(
            agent.vehicle, input, dt, ground, ground_context);
        if (result.status != VehicleStepStatus::Advanced ||
            !advance_route(agent, std::fmax(0.0f, result.signed_distance))) {
            agent = {};
            --active_count_;
            continue;
        }
    }
    resolve_contacts(player, ground, ground_context);
}

const TrafficAgent* TrafficSimulation::agent(std::size_t index) const {
    return agents_ != nullptr && index < capacity_ && agents_[index].active
               ? &agents_[index]
               : nullptr;
}

} // namespace nfsmw::drive
