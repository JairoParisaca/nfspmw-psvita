#pragma once

#include "nfsmw/drive/vehicle_simulation.hpp"
#include "nfsmw/platform/file.hpp"

#include <cstddef>

namespace nfsmw::drive {

struct RaceGate {
    Point3 position{};
    float radius = 0.0f;
    float distance = 0.0f;
    float vertical_radius = 15.0f;
};

struct RaceRouteParameters {
    float start_fraction = 0.0f;
    float start_speed = 0.0f;
    float start_time = 0.0f;
    float opponent_start = 0.0f;
    float opponent_lateral = 0.0f;
};

// Bounded reader for the NFR1 route prepared by the reference project. The
// caller owns the arrays, so malformed route files cannot grow the Vita heap.
class RaceRoute {
public:
    RaceRoute(Point3* points, std::size_t point_capacity,
              float* cumulative_lengths, std::size_t length_capacity,
              RaceGate* gates, std::size_t gate_capacity);

    bool load(const char* path);
    void clear();
    bool loaded() const { return loaded_; }

    const RaceRouteParameters& parameters() const { return parameters_; }
    std::size_t point_count() const { return point_count_; }
    std::size_t gate_count() const { return gate_count_; }
    float total_length() const { return total_length_; }
    const Point3* point(std::size_t index) const;
    const RaceGate* gate(std::size_t index) const;
    const RaceGate* next_gate(float progress) const;
    bool sample(float distance, Point3& position, float* yaw = nullptr) const;
    // Projects a vehicle position onto a bounded neighborhood of the route.
    // Heading participates in the score so overlapping outbound/return lanes
    // do not silently swap branches after a wall correction.
    bool project(const Point3& position, float vehicle_yaw,
                 float distance_hint, float max_distance,
                 float& projected_distance) const;

private:
    bool read_exact(platform::FileHandle file, void* output,
                    unsigned bytes) const;
    bool valid_point(const Point3& point) const;
    static float distance_xy(const Point3& left, const Point3& right);

    Point3* points_ = nullptr;
    float* cumulative_lengths_ = nullptr;
    RaceGate* gates_ = nullptr;
    std::size_t point_capacity_ = 0;
    std::size_t length_capacity_ = 0;
    std::size_t gate_capacity_ = 0;
    std::size_t point_count_ = 0;
    std::size_t gate_count_ = 0;
    float total_length_ = 0.0f;
    RaceRouteParameters parameters_{};
    bool loaded_ = false;
};

} // namespace nfsmw::drive
