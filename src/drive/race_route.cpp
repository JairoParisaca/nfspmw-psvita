#include "nfsmw/drive/race_route.hpp"

#include <cmath>
#include <cstring>

namespace nfsmw::drive {
namespace {
bool finite(float value) { return std::isfinite(value); }
}

RaceRoute::RaceRoute(Point3* points, std::size_t point_capacity,
                     float* cumulative_lengths, std::size_t length_capacity,
                     RaceGate* gates, std::size_t gate_capacity)
    : points_(points), cumulative_lengths_(cumulative_lengths), gates_(gates),
      point_capacity_(point_capacity), length_capacity_(length_capacity),
      gate_capacity_(gate_capacity) {}

void RaceRoute::clear() {
    point_count_ = 0;
    gate_count_ = 0;
    total_length_ = 0.0f;
    parameters_ = {};
    loaded_ = false;
}

bool RaceRoute::read_exact(platform::FileHandle file, void* output,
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

bool RaceRoute::valid_point(const Point3& point) const {
    return finite(point.x) && finite(point.y) && finite(point.z) &&
           std::fabs(point.x) <= 32768.0f &&
           std::fabs(point.y) <= 32768.0f &&
           std::fabs(point.z) <= 32768.0f;
}

float RaceRoute::distance_xy(const Point3& left, const Point3& right) {
    return std::hypot(left.x - right.x, left.y - right.y);
}

bool RaceRoute::load(const char* path) {
    clear();
    if (path == nullptr || points_ == nullptr || cumulative_lengths_ == nullptr ||
        gates_ == nullptr || point_capacity_ < 2 ||
        length_capacity_ < point_capacity_ || gate_capacity_ == 0) {
        return false;
    }
    const platform::FileHandle file = platform::open_file(
        path, platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    std::uint32_t header[4]{};
    float values[4]{};
    bool ok = read_exact(file, header, sizeof(header)) &&
              std::memcmp(header, "NFR1", 4) == 0 &&
              (header[1] == 2u || header[1] == 3u) &&
              header[2] >= 2u && header[2] <= 4096u && header[3] > 0u &&
              header[3] <= 32u && header[2] <= point_capacity_ &&
              header[2] <= length_capacity_ && header[3] <= gate_capacity_ &&
              read_exact(file, values, sizeof(values));
    if (ok) {
        for (float value : values) {
            ok = ok && finite(value);
        }
        ok = ok && values[0] >= 0.0f && values[0] < 1.0f &&
             values[1] >= 0.0f && values[1] <= 100.0f &&
             values[2] >= 0.0f && values[2] <= 3600.0f &&
             values[3] >= 0.0f && values[3] <= 30000.0f;
    }
    float lateral = 0.0f;
    if (ok && header[1] == 3u) {
        ok = read_exact(file, &lateral, sizeof(lateral)) && finite(lateral) &&
             std::fabs(lateral) <= 20.0f;
    }
    if (ok) {
        parameters_ = {values[0], values[1], values[2], values[3], lateral};
        point_count_ = header[2];
        gate_count_ = header[3];
        ok = read_exact(file, points_, static_cast<unsigned>(
            point_count_ * sizeof(Point3)));
    }
    for (std::size_t i = 0; ok && i < point_count_; ++i) {
        ok = valid_point(points_[i]);
        if (i != 0 && ok) {
            const float segment = distance_xy(points_[i - 1], points_[i]);
            ok = finite(segment) && segment > 0.001f && segment <= 200.0f;
        }
        if (ok) {
            cumulative_lengths_[i] = i == 0 ? 0.0f
                : cumulative_lengths_[i - 1] +
                    distance_xy(points_[i - 1], points_[i]);
        }
    }
    if (ok) {
        total_length_ = cumulative_lengths_[point_count_ - 1];
        ok = finite(total_length_) && total_length_ >= 100.0f &&
             total_length_ <= 30000.0f;
    }
    const unsigned gate_bytes = header[1] == 3u ? 24u : 20u;
    for (std::size_t i = 0; ok && i < gate_count_; ++i) {
        unsigned char record[24]{};
        ok = read_exact(file, record, gate_bytes);
        if (!ok) {
            break;
        }
        std::memcpy(&gates_[i].position, record, sizeof(Point3));
        std::memcpy(&gates_[i].radius, record + 12, sizeof(float));
        std::memcpy(&gates_[i].distance, record + 16, sizeof(float));
        if (header[1] == 3u) {
            std::memcpy(&gates_[i].vertical_radius, record + 20,
                        sizeof(float));
        } else {
            gates_[i].vertical_radius = 15.0f;
        }
        const RaceGate& gate = gates_[i];
        ok = valid_point(gate.position) && finite(gate.radius) &&
             finite(gate.distance) && finite(gate.vertical_radius) &&
             gate.radius >= 1.0f && gate.radius <= 200.0f &&
             gate.vertical_radius >= 1.0f && gate.vertical_radius <= 200.0f &&
             gate.distance >= 0.0f && gate.distance <= total_length_ + 1.0f &&
             (i == 0 || gate.distance > gates_[i - 1].distance);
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

const Point3* RaceRoute::point(std::size_t index) const {
    return loaded_ && index < point_count_ ? &points_[index] : nullptr;
}

const RaceGate* RaceRoute::gate(std::size_t index) const {
    return loaded_ && index < gate_count_ ? &gates_[index] : nullptr;
}

const RaceGate* RaceRoute::next_gate(float progress) const {
    if (!loaded_ || !finite(progress)) {
        return nullptr;
    }
    for (std::size_t i = 0; i < gate_count_; ++i) {
        if (gates_[i].distance > progress) {
            return &gates_[i];
        }
    }
    return nullptr;
}

bool RaceRoute::sample(float distance, Point3& position, float* yaw) const {
    if (!loaded_ || !finite(distance)) {
        return false;
    }
    distance = distance < 0.0f ? 0.0f :
        distance > total_length_ ? total_length_ : distance;
    std::size_t segment = 0;
    while (segment + 1 < point_count_ - 1 &&
           cumulative_lengths_[segment + 1] < distance) {
        ++segment;
    }
    const float length = cumulative_lengths_[segment + 1] -
                         cumulative_lengths_[segment];
    const float t = length > 0.0f
        ? (distance - cumulative_lengths_[segment]) / length : 0.0f;
    const Point3& left = points_[segment];
    const Point3& right = points_[segment + 1];
    position = {left.x + (right.x - left.x) * t,
                left.y + (right.y - left.y) * t,
                left.z + (right.z - left.z) * t};
    if (yaw != nullptr) {
        *yaw = std::atan2(right.x - left.x, right.y - left.y);
    }
    return true;
}

} // namespace nfsmw::drive
