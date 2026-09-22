#include "nfsmw/drive/traffic_graph.hpp"

#include <cmath>
#include <cstring>

namespace nfsmw::drive {
namespace {

constexpr std::uint32_t kMaxRoads = 131072u;

} // namespace

bool TrafficGraph::read_exact(platform::FileHandle file, void* output,
                              unsigned bytes) const {
    auto* cursor = static_cast<unsigned char*>(output);
    unsigned remaining = bytes;
    while (remaining != 0) {
        const int amount = platform::read_file(file, cursor, remaining);
        if (amount <= 0 || static_cast<unsigned>(amount) > remaining) {
            return false;
        }
        cursor += amount;
        remaining -= static_cast<unsigned>(amount);
    }
    return true;
}

bool TrafficGraph::valid_point(const Point3& point) {
    return std::isfinite(point.x) && std::isfinite(point.y) &&
           std::isfinite(point.z) && std::fabs(point.x) < 32768.0f &&
           std::fabs(point.y) < 32768.0f && std::fabs(point.z) < 32768.0f;
}

float TrafficGraph::distance(const Point3& left, const Point3& right) {
    return std::hypot(left.x - right.x, left.y - right.y);
}

void TrafficGraph::clear() {
    road_count_ = 0;
    loaded_ = false;
}

bool TrafficGraph::load(const char* path) {
    clear();
    if (path == nullptr || roads_ == nullptr || capacity_ == 0) {
        return false;
    }
    const platform::FileHandle file = platform::open_file(
        path, platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }

    std::uint32_t header[3]{};
    bool ok = read_exact(file, header, sizeof(header)) &&
              std::memcmp(header, "NFTR", 4) == 0 && header[1] == 1u &&
              header[2] > 0u && header[2] <= kMaxRoads &&
              header[2] <= capacity_;
    if (ok) {
        road_count_ = header[2];
        ok = read_exact(file, roads_, static_cast<unsigned>(
            road_count_ * sizeof(TrafficRoad)));
    }
    for (std::size_t i = 0; ok && i < road_count_; ++i) {
        const TrafficRoad& current = roads_[i];
        ok = valid_point(current.start) && valid_point(current.end) &&
             distance(current.start, current.end) >= 0.05f;
        for (unsigned branch = 0; ok && branch < 4; ++branch) {
            const std::uint32_t next_index = current.next[branch];
            if (next_index == kNoTrafficRoad) {
                continue;
            }
            if (next_index >= road_count_ ||
                distance(current.end, roads_[next_index].start) > 0.05f ||
                std::fabs(current.end.z - roads_[next_index].start.z) >
                    0.05f) {
                ok = false;
            }
        }
    }
    if (ok) {
        unsigned char extra = 0;
        ok = platform::read_file(file, &extra, 1) == 0;
    }
    platform::close_file(file);
    if (!ok) {
        clear();
        return false;
    }
    loaded_ = true;
    return true;
}

const TrafficRoad* TrafficGraph::road(std::size_t index) const {
    return loaded_ && index < road_count_ ? &roads_[index] : nullptr;
}

std::uint32_t TrafficGraph::next_index(std::size_t index,
                                       unsigned branch) const {
    if (!loaded_ || index >= road_count_ || branch >= 4) {
        return kNoTrafficRoad;
    }
    return roads_[index].next[branch];
}

const TrafficRoad* TrafficGraph::next(std::size_t index,
                                       unsigned branch) const {
    const std::uint32_t index_value = next_index(index, branch);
    return index_value == kNoTrafficRoad ? nullptr : road(index_value);
}

bool TrafficGraph::sample(std::size_t index, float amount, float lane_offset,
                          Point3& position, float* yaw) const {
    const TrafficRoad* segment = road(index);
    if (segment == nullptr || !std::isfinite(amount) ||
        !std::isfinite(lane_offset)) {
        return false;
    }
    amount = amount < 0.0f ? 0.0f : amount > 1.0f ? 1.0f : amount;
    const float dx = segment->end.x - segment->start.x;
    const float dy = segment->end.y - segment->start.y;
    const float segment_yaw = std::atan2(dx, dy);
    position = {
        segment->start.x + dx * amount + std::cos(segment_yaw) * lane_offset,
        segment->start.y + dy * amount - std::sin(segment_yaw) * lane_offset,
        segment->start.z +
            (segment->end.z - segment->start.z) * amount};
    if (yaw != nullptr) {
        *yaw = segment_yaw;
    }
    return valid_point(position);
}

} // namespace nfsmw::drive
