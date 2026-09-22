#include "nfsmw/drive/traffic_vehicle.hpp"

#include "nfsmw/platform/file.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace nfsmw::drive {
namespace {

bool join_path(const char* directory, const char* name, char* output,
               std::size_t capacity) {
    if (directory == nullptr || name == nullptr || output == nullptr ||
        capacity == 0) {
        return false;
    }
    const int written = std::snprintf(output, capacity, "%s/%s", directory,
                                      name);
    return written > 0 && static_cast<std::size_t>(written) < capacity;
}

bool read_file(const char* path, void* output, std::size_t capacity,
               std::size_t& bytes_read) {
    bytes_read = 0;
    if (path == nullptr || output == nullptr || capacity == 0) {
        return false;
    }
    const platform::FileHandle file = platform::open_file(
        path, platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    const std::int64_t end = platform::seek_file(file, 0, platform::SeekEnd);
    if (end <= 0 || static_cast<std::uint64_t>(end) > capacity ||
        platform::seek_file(file, 0, platform::SeekSet) < 0) {
        platform::close_file(file);
        return false;
    }
    const std::size_t expected = static_cast<std::size_t>(end);
    auto* destination = static_cast<std::uint8_t*>(output);
    while (bytes_read < expected) {
        const unsigned request = static_cast<unsigned>(
            expected - bytes_read > 0x400000u ? 0x400000u :
                                                 expected - bytes_read);
        const int count = platform::read_file(file, destination + bytes_read,
                                               request);
        if (count <= 0) {
            platform::close_file(file);
            return false;
        }
        bytes_read += static_cast<std::size_t>(count);
    }
    platform::close_file(file);
    return bytes_read == expected;
}

std::uint32_t read_u32(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[3]) << 24u);
}

float read_f32(const std::uint8_t* bytes) {
    float value = 0.0f;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

} // namespace

TrafficVehiclePack::TrafficVehiclePack(
    TrafficVehicleTriangle* triangles, std::size_t triangle_capacity,
    std::uint32_t* atlas_pixels, std::size_t atlas_pixel_capacity,
    std::uint8_t* parts, std::size_t part_capacity)
    : triangles_(triangles), triangle_capacity_(triangle_capacity),
      atlas_pixels_(atlas_pixels), atlas_pixel_capacity_(atlas_pixel_capacity),
      parts_(parts), part_capacity_(part_capacity) {}

void TrafficVehiclePack::clear() {
    loaded_ = false;
    triangle_count_ = 0;
    atlas_width_ = 0;
    atlas_height_ = 0;
    metadata_ = {};
    part_count_ = 0;
}

bool TrafficVehiclePack::load(const char* model_directory) {
    clear();
    if (triangles_ == nullptr || atlas_pixels_ == nullptr ||
        triangle_capacity_ == 0 || atlas_pixel_capacity_ == 0) {
        return false;
    }
    char mesh_path[320]{};
    char atlas_path[320]{};
    if (!join_path(model_directory, "car.nfc", mesh_path,
                   sizeof(mesh_path)) ||
        !join_path(model_directory, "car.rgba", atlas_path,
                   sizeof(atlas_path))) {
        return false;
    }
    // The fixed cap keeps corrupt generated files from consuming the Vita
    // data segment. One NFCT record is always 64 bytes.
    constexpr std::size_t kHeader = 12;
    constexpr std::size_t kMaxBytes = kHeader + 64u * 6000u;
    alignas(16) static std::uint8_t mesh_bytes[kMaxBytes];
    std::size_t mesh_size = 0;
    if (!read_file(mesh_path, mesh_bytes, sizeof(mesh_bytes), mesh_size) ||
        mesh_size < kHeader || std::memcmp(mesh_bytes, "NFCT", 4) != 0 ||
        read_u32(mesh_bytes + 4) != 1u) {
        return false;
    }
    const std::uint32_t count = read_u32(mesh_bytes + 8);
    if (count == 0 || count > triangle_capacity_ ||
        mesh_size != kHeader + static_cast<std::size_t>(count) * 64u) {
        return false;
    }
    std::memcpy(triangles_, mesh_bytes + kHeader,
                static_cast<std::size_t>(count) * 64u);
    // Generated packs are trusted only after their scalar data has been
    // checked. This keeps a malformed asset from injecting NaN/inf into the
    // projection and rasterizer hot paths on the Vita.
    for (std::size_t index = 0; index < count; ++index) {
        const TrafficVehicleTriangle& triangle = triangles_[index];
        for (float value : triangle.position) {
            if (!std::isfinite(value) || std::fabs(value) > 100000.0f) {
                clear();
                return false;
            }
        }
        for (float value : triangle.uv) {
            if (!std::isfinite(value) || std::fabs(value) > 16.0f) {
                clear();
                return false;
            }
        }
    }

    constexpr unsigned kAtlasWidth = 512;
    constexpr unsigned kAtlasHeight = 512;
    constexpr std::size_t kAtlasPixels =
        static_cast<std::size_t>(kAtlasWidth) * kAtlasHeight;
    if (atlas_pixel_capacity_ < kAtlasPixels) {
        clear();
        return false;
    }
    std::size_t atlas_size = 0;
    if (!read_file(atlas_path, atlas_pixels_, kAtlasPixels * 4u, atlas_size) ||
        atlas_size != kAtlasPixels * 4u) {
        clear();
        return false;
    }
    char metadata_path[320]{};
    if (!join_path(model_directory, "car.nfa", metadata_path,
                   sizeof(metadata_path))) {
        clear();
        return false;
    }
    const platform::FileHandle metadata_file = platform::open_file(
        metadata_path, platform::ReadOnly, 0);
    if (metadata_file >= 0) {
        platform::close_file(metadata_file);
        constexpr std::size_t kMetadataHeader = 12;
        constexpr std::size_t kMetadataFloats = 15;
        constexpr std::size_t kMetadataBytes =
            kMetadataHeader + kMetadataFloats * sizeof(float) + 6000u;
        alignas(16) static std::uint8_t metadata_bytes[kMetadataBytes];
        std::size_t metadata_size = 0;
        if (!read_file(metadata_path, metadata_bytes, sizeof(metadata_bytes),
                       metadata_size) || metadata_size <
                       kMetadataHeader + kMetadataFloats * sizeof(float) ||
            std::memcmp(metadata_bytes, "NFAW", 4) != 0 ||
            read_u32(metadata_bytes + 4) != 1u ||
            read_u32(metadata_bytes + 8) != count) {
            clear();
            return false;
        }
        const std::size_t flags_offset =
            kMetadataHeader + kMetadataFloats * sizeof(float);
        if (metadata_size != flags_offset + count) {
            clear();
            return false;
        }
        if (parts_ != nullptr && part_capacity_ < count) {
            clear();
            return false;
        }
        for (unsigned index = 0; index < 12u; ++index) {
            metadata_.wheel_pivots[index] = read_f32(
                metadata_bytes + kMetadataHeader + index * sizeof(float));
            if (!std::isfinite(metadata_.wheel_pivots[index]) ||
                std::fabs(metadata_.wheel_pivots[index]) > 100000.0f) {
                clear();
                return false;
            }
        }
        metadata_.wheel_radius = read_f32(
            metadata_bytes + kMetadataHeader + 12u * sizeof(float));
        if (!std::isfinite(metadata_.wheel_radius) ||
            metadata_.wheel_radius < 0.0f ||
            metadata_.wheel_radius > 1000.0f) {
            clear();
            return false;
        }
        for (std::size_t index = 0; index < count; ++index) {
            const std::uint8_t part = metadata_bytes[flags_offset + index];
            if (part > 5u) {
                clear();
                return false;
            }
            if (parts_ != nullptr) {
                parts_[index] = part;
            }
        }
        part_count_ = parts_ != nullptr ? count : 0;
    }
    triangle_count_ = count;
    atlas_width_ = kAtlasWidth;
    atlas_height_ = kAtlasHeight;
    loaded_ = true;
    return true;
}

} // namespace nfsmw::drive
