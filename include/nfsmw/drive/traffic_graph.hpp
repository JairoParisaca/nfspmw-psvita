#pragma once

#include "nfsmw/drive/vehicle_simulation.hpp"
#include "nfsmw/platform/file.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

constexpr std::uint32_t kNoTrafficRoad = 0xffffffffu;

struct TrafficRoad {
    Point3 start{};
    Point3 end{};
    std::uint32_t next[4] = {
        kNoTrafficRoad, kNoTrafficRoad, kNoTrafficRoad, kNoTrafficRoad};
};

static_assert(sizeof(TrafficRoad) == 40,
              "NFTR traffic road wire layout must stay packed");

// Bounded NFTR road graph reader. The caller owns the road array, so a bad
// graph cannot allocate unbounded memory on Vita. NPC code can sample a lane
// through this API without knowing the binary format.
class TrafficGraph {
public:
    TrafficGraph(TrafficRoad* roads, std::size_t capacity)
        : roads_(roads), capacity_(capacity) {}

    bool load(const char* path);
    void clear();
    bool loaded() const { return loaded_; }
    std::size_t road_count() const { return road_count_; }

    const TrafficRoad* road(std::size_t index) const;
    std::uint32_t next_index(std::size_t index, unsigned branch = 0) const;
    const TrafficRoad* next(std::size_t index, unsigned branch = 0) const;
    bool sample(std::size_t index, float amount, float lane_offset,
                Point3& position, float* yaw = nullptr) const;

private:
    bool read_exact(platform::FileHandle file, void* output,
                    unsigned bytes) const;
    static bool valid_point(const Point3& point);
    static float distance(const Point3& left, const Point3& right);

    TrafficRoad* roads_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t road_count_ = 0;
    bool loaded_ = false;
};

} // namespace nfsmw::drive
