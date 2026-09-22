#pragma once

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

// A compact triangle record produced by tools/original_traffic_pack.py.
// Positions are in vehicle-local XY ground space with Z up; UVs address the
// model's 512x512 RGBA atlas. The record is intentionally backend-neutral so
// the software renderer and a future GXM uploader consume the same data.
struct TrafficVehicleTriangle {
    float position[9]{};
    float uv[6]{};
    std::uint32_t color = 0xffffffffu;
};

static_assert(sizeof(TrafficVehicleTriangle) == 64,
              "NFCT triangle must remain a 64-byte record");

struct TrafficVehicleMetadata {
    float wheel_pivots[12]{};
    float wheel_radius = 0.0f;
};

class TrafficVehiclePack {
public:
    TrafficVehiclePack(TrafficVehicleTriangle* triangles,
                       std::size_t triangle_capacity,
                       std::uint32_t* atlas_pixels,
                       std::size_t atlas_pixel_capacity,
                       std::uint8_t* parts = nullptr,
                       std::size_t part_capacity = 0);

    TrafficVehiclePack(const TrafficVehiclePack&) = delete;
    TrafficVehiclePack& operator=(const TrafficVehiclePack&) = delete;

    void clear();
    // Loads car.nfc and car.rgba from a generated model directory. car.nfa
    // and car.json are optional metadata and are not required for rendering.
    bool load(const char* model_directory);

    bool loaded() const { return loaded_; }
    std::size_t triangle_count() const { return triangle_count_; }
    const TrafficVehicleTriangle* triangles() const { return triangles_; }
    const std::uint32_t* atlas_pixels() const { return atlas_pixels_; }
    unsigned atlas_width() const { return atlas_width_; }
    unsigned atlas_height() const { return atlas_height_; }
    unsigned part(std::size_t index) const {
        return parts_ != nullptr && index < part_count_ ? parts_[index] : 0u;
    }
    const TrafficVehicleMetadata& metadata() const { return metadata_; }

private:
    TrafficVehicleTriangle* triangles_ = nullptr;
    std::size_t triangle_capacity_ = 0;
    std::uint32_t* atlas_pixels_ = nullptr;
    std::size_t atlas_pixel_capacity_ = 0;
    std::uint8_t* parts_ = nullptr;
    std::size_t part_capacity_ = 0;
    std::size_t part_count_ = 0;
    std::size_t triangle_count_ = 0;
    unsigned atlas_width_ = 0;
    unsigned atlas_height_ = 0;
    TrafficVehicleMetadata metadata_{};
    bool loaded_ = false;
};

} // namespace nfsmw::drive
