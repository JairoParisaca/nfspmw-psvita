#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t kWorldRoot = 0x80134000u;
constexpr std::uint32_t kGroup = 0x80134010u;
constexpr std::uint32_t kGeometry = 0x80134100u;
constexpr std::uint32_t kInstance = 0x00134011u;
constexpr std::uint32_t kMeshRef = 0x00134012u;
constexpr std::uint32_t kVertex = 0x00134b02u;
constexpr std::uint32_t kIndex = 0x00134b03u;
constexpr std::uint32_t kExtraVertex = 0x00134b01u;
constexpr std::uint32_t kMaterial = 0x00134c02u;
constexpr std::uint32_t kBpack = 0xb3300000u;
constexpr std::uint32_t kTpkManifest = 0x33310001u;

std::uint32_t u32(const Bytes& data, std::size_t offset) {
    if (offset + 4u > data.size()) {
        return 0;
    }
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1u]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2u]) << 16u) |
           (static_cast<std::uint32_t>(data[offset + 3u]) << 24u);
}

bool printable(std::uint8_t value) {
    return value >= 0x20u && value <= 0x7eu;
}

std::string printable_run(const Bytes& data, std::size_t offset,
                          std::size_t size) {
    if (offset >= data.size()) {
        return {};
    }
    const std::size_t end = std::min(data.size(), offset + size);
    std::size_t begin = offset;
    while (begin < end && !printable(data[begin])) {
        ++begin;
    }
    std::size_t cursor = begin;
    while (cursor < end && printable(data[cursor])) {
        ++cursor;
    }
    return begin == cursor
        ? std::string{}
        : std::string(reinterpret_cast<const char*>(data.data() + begin),
                      cursor - begin);
}

bool bounds(const Bytes& data, std::size_t offset, std::uint32_t size) {
    return offset <= data.size() && data.size() - offset >= 8u &&
           static_cast<std::size_t>(size) <= data.size() - offset - 8u;
}

float f32(const Bytes& data, std::size_t offset) {
    float value = 0.0f;
    if (offset + sizeof(value) <= data.size()) {
        std::memcpy(&value, data.data() + offset, sizeof(value));
    }
    return value;
}

bool finite_position(const Bytes& data, std::size_t offset) {
    const float x = f32(data, offset);
    const float y = f32(data, offset + 4u);
    const float z = f32(data, offset + 8u);
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
           std::fabs(x) <= 20000.0f && std::fabs(y) <= 20000.0f &&
           std::fabs(z) <= 20000.0f;
}

bool finite_unit_vector(const Bytes& data, std::size_t offset) {
    const float x = f32(data, offset);
    const float y = f32(data, offset + 4u);
    const float z = f32(data, offset + 8u);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
        return false;
    }
    const float length_squared = x * x + y * y + z * z;
    return length_squared >= 0.85f && length_squared <= 1.15f;
}

void report_stride_candidate(const Bytes& data, std::size_t data_begin,
                             std::size_t payload_bytes, std::size_t stride) {
    if (payload_bytes == 0u || payload_bytes % stride != 0u) {
        return;
    }
    const std::size_t count = payload_bytes / stride;
    std::cout << "      stride_candidate=" << stride
              << " count=" << count
              << " pos0=" << finite_position(data, data_begin)
              << " normal0=" << finite_unit_vector(data, data_begin)
              << " first=";
    const std::size_t float_count = std::min<std::size_t>(6u, stride / 4u);
    std::cout << std::fixed << std::setprecision(4);
    for (std::size_t i = 0u; i < float_count; ++i) {
        if (i != 0u) {
            std::cout << ',';
        }
        std::cout << f32(data, data_begin + i * 4u);
    }
    std::cout << std::defaultfloat << "\n";
    if (count > 1u) {
        std::cout << "        second=";
        for (std::size_t i = 0u; i < float_count; ++i) {
            if (i != 0u) {
                std::cout << ',';
            }
            std::cout << f32(data, data_begin + stride + i * 4u);
        }
        std::cout << "\n";
    }
}

const char* tag_name(std::uint32_t tag) {
    switch (tag) {
    case kWorldRoot: return "world_root";
    case 0x80134001u: return "world_meta";
    case 0x00134002u: return "world_header";
    case 0x00134003u: return "manifest";
    case 0x80134008u: return "marker";
    case kGroup: return "instance_group";
    case kInstance: return "instance_header";
    case kMeshRef: return "mesh_ref";
    case kGeometry: return "geometry";
    case 0x00134900u: return "mesh_header";
    case kExtraVertex: return "extra_vertex";
    case kVertex: return "vertex_buffer";
    case kIndex: return "index_buffer";
    case kMaterial: return "material";
    case kBpack: return "bpack";
    case kTpkManifest: return "tpk_manifest";
    default: return nullptr;
    }
}

void count_tags(const Bytes& data, std::set<std::uint32_t>& found) {
    for (std::size_t offset = 0; offset + 8u <= data.size(); offset += 4u) {
        const std::uint32_t tag = u32(data, offset);
        if (tag_name(tag) != nullptr) {
            found.insert(tag);
        }
    }
}

std::size_t embedded_tpk_offset(const Bytes& data) {
    if (data.size() < 0x90u) {
        return data.size();
    }
    std::size_t offset = u32(data, 0x88u);
    while (offset + 8u <= data.size() && u32(data, offset) == 0u &&
           u32(data, offset + 4u) < 0x1000u &&
           bounds(data, offset, u32(data, offset + 4u))) {
        offset += 8u + u32(data, offset + 4u);
    }
    return offset;
}

struct WorldSummary {
    std::uint32_t geometries = 0;
    std::uint32_t instances = 0;
    std::uint32_t mesh_refs = 0;
    std::uint32_t vertex_buffers = 0;
    std::uint32_t index_buffers = 0;
    std::uint32_t extra_vertex_buffers = 0;
    std::set<std::string> materials;
    std::set<std::string> instance_names;
};

void report_geometry_buffers(const Bytes& data, std::size_t geometry_offset,
                             std::size_t payload, std::size_t size,
                             unsigned geometry_index) {
    const std::size_t end = payload + size;
    std::cout << "  geometry[" << geometry_index << "] offset=0x" << std::hex
              << geometry_offset << " size=0x" << size << std::dec << "\n";
    for (std::size_t offset = payload; offset + 8u <= end;) {
        const std::uint32_t tag = u32(data, offset);
        const std::uint32_t chunk_size = u32(data, offset + 4u);
        if (!bounds(data, offset, chunk_size) ||
            offset + 8u + chunk_size > end) {
            break;
        }
        if (tag == kVertex || tag == kExtraVertex || tag == kIndex) {
            std::size_t prefix = 0u;
            // Raw 0x00134B01 streams use a 4-byte 0x11 alignment pattern;
            // 0x00134B02 descriptor/index payloads use the 8-byte form.
            // Keeping this distinction matters: BMW geometry #7, for
            // example, has 0x4c bytes of 0x11 padding before a 36-byte
            // stream. Reading only 8-byte units leaves four padding bytes in
            // the payload and creates a false 32-byte candidate.
            const std::size_t alignment = tag == kExtraVertex ? 4u : 8u;
            while (prefix + alignment <= chunk_size) {
                bool all_11 = true;
                for (std::size_t i = 0; i < alignment; ++i) {
                    if (data[offset + 8u + prefix + i] != 0x11u) {
                        all_11 = false;
                        break;
                    }
                }
                if (!all_11) {
                    break;
                }
                prefix += alignment;
            }
            if (tag == kVertex && chunk_size >= 40u && prefix == 8u) {
                // The verified world layout has 8-byte alignment, a 24-byte
                // bounding box and an 8-byte stream descriptor before data.
                prefix = 40u;
            }
            const std::size_t payload_bytes = chunk_size > prefix
                ? chunk_size - prefix : 0u;
            std::cout << "    " << (tag == kVertex ? "vertex" :
                                     tag == kIndex ? "index" : "extra_vertex")
                      << " offset=0x" << std::hex << offset
                      << " chunk=0x" << chunk_size
                      << " prefix=0x" << prefix << std::dec
                      << " payload=" << payload_bytes;
            if (tag == kVertex) {
                std::cout << " stride36=" << (payload_bytes % 36u == 0u)
                          << " stride32=" << (payload_bytes % 32u == 0u)
                          << " stride48=" << (payload_bytes % 48u == 0u);
            } else if (tag == kIndex && payload_bytes % 2u == 0u) {
                std::uint16_t minimum = 0xffffu;
                std::uint16_t maximum = 0u;
                std::uint32_t restart_count = 0u;
                for (std::size_t i = 0; i < payload_bytes; i += 2u) {
                    const std::uint16_t value = static_cast<std::uint16_t>(
                        data[offset + 8u + prefix + i] |
                        (static_cast<std::uint16_t>(
                             data[offset + 8u + prefix + i + 1u]) << 8u));
                    minimum = std::min(minimum, value);
                    maximum = std::max(maximum, value);
                    restart_count += value == 0xffffu ? 1u : 0u;
                }
                std::cout << " count=" << payload_bytes / 2u
                          << " min=" << minimum << " max=" << maximum
                          << " ffff=" << restart_count;
            }
            std::cout << "\n";
            if (tag == kExtraVertex && payload_bytes != 0u) {
                // A 0x00134B01 payload is a raw stream, but its attribute
                // layout is not uniform across cars and frontend worlds.
                // Report only exact candidates; divisibility is evidence,
                // not proof, so the first records are printed as floats and
                // checked for finite position/normal-like values.
                const std::size_t data_begin = offset + 8u + prefix;
                for (const std::size_t stride : {12u, 24u, 32u, 36u,
                                                  40u, 44u, 48u, 60u,
                                                  64u}) {
                    report_stride_candidate(data, data_begin, payload_bytes,
                                            stride);
                }
            }
            if (tag == kVertex) {
                // Some complex world geometries use 0x00134B02 as a compact
                // descriptor table rather than as a flat vertex stream. The
                // verified BACKDROP_CAST_SHADOW_MAP block starts after an
                // eight-byte 0x11 alignment prefix and contains 55 records
                // of 0x68 bytes: 8 + 55 * 0x68 == 0x1660.
                // Descriptor-form 0x00134B02 chunks use exactly eight bytes
                // of 0x11 alignment. The same 0x68 record shape is present
                // in the small and large world geometries; raw 0x00134B01
                // streams are classified separately above.
                constexpr std::size_t descriptor_prefix = 8u;
                const std::size_t descriptor_bytes =
                    chunk_size >= descriptor_prefix
                        ? chunk_size - descriptor_prefix : 0u;
                const std::size_t descriptor_base =
                    offset + 8u + descriptor_prefix;
                const bool has_alignment =
                    chunk_size >= descriptor_prefix &&
                    data[offset + 8u] == 0x11u &&
                    data[offset + 9u] == 0x11u &&
                    data[offset + 10u] == 0x11u &&
                    data[offset + 11u] == 0x11u &&
                    data[offset + 12u] == 0x11u &&
                    data[offset + 13u] == 0x11u &&
                    data[offset + 14u] == 0x11u &&
                    data[offset + 15u] == 0x11u;
                const std::size_t descriptor_count =
                    descriptor_bytes / 0x68u;
                const bool has_descriptor_shape =
                    has_alignment && descriptor_count != 0u &&
                    descriptor_bytes % 0x68u == 0u;
                auto descriptor_is_plausible = [&](std::size_t d) {
                    const std::uint32_t flags = u32(data, d + 0x38u);
                    const std::uint32_t vertex_count = u32(data, d + 0x3cu);
                    const std::uint32_t triangle_count = u32(data, d + 0x40u);
                    const std::uint32_t index_count = u32(data, d + 0x5cu);
                    const bool known_flags =
                        flags == 0x00004000u ||
                        flags == 0x00224000u ||
                        flags == 0x002a4000u;
                    return known_flags && vertex_count != 0u &&
                           triangle_count != 0u &&
                           index_count == triangle_count * 3u;
                };
                if (has_descriptor_shape &&
                    descriptor_is_plausible(descriptor_base)) {
                    std::cout << "    descriptor_table base=0x" << std::hex
                              << descriptor_base << " stride=0x68 count="
                              << std::dec << descriptor_count << "\n";
                    for (std::size_t i = 0; i < descriptor_count; ++i) {
                        const std::size_t d = descriptor_base + i * 0x68u;
                        const std::uint32_t flags = u32(data, d + 0x38u);
                        const std::uint32_t vertex_count = u32(data, d + 0x3cu);
                        const std::uint32_t triangle_count = u32(data, d + 0x40u);
                        const std::uint32_t index_offset = u32(data, d + 0x44u);
                        const std::uint32_t index_count = u32(data, d + 0x5cu);
                        const std::uint32_t field_30 = u32(data, d + 0x30u);
                        const std::uint32_t field_34 = u32(data, d + 0x34u);
                        std::cout << "      submesh[" << i << "] flags=0x"
                                  << std::hex << flags << std::dec
                                  << " vertices=" << vertex_count
                                  << " triangles=" << triangle_count
                                  << " index_offset=" << index_offset
                                  << " index_count=" << index_count
                                  << " tri_x3="
                                  << static_cast<std::uint64_t>(triangle_count) * 3u
                                  << " field30=" << field_30
                                  << " field34=" << field_34 << "\n";
                    }
                }
            }
        } else if (tag == kMaterial) {
            const std::string material = printable_run(
                data, offset + 8u, chunk_size);
            std::cout << "    material offset=0x" << std::hex << offset
                      << std::dec << " name=" << material << "\n";
        }
        offset += 8u + chunk_size;
    }
}

void scan_world_tree(const Bytes& data, std::size_t offset, std::size_t end,
                     WorldSummary& summary, unsigned depth = 0) {
    if (depth > 8u) {
        return;
    }
    while (offset + 8u <= end) {
        const std::uint32_t tag = u32(data, offset);
        const std::uint32_t size = u32(data, offset + 4u);
        if (!bounds(data, offset, size) || offset + 8u + size > end) {
            return;
        }
        const std::size_t payload = offset + 8u;
        const std::size_t chunk_end = payload + size;
        if (tag == kGroup || tag == kGeometry) {
            if (tag == kGeometry) {
                ++summary.geometries;
                report_geometry_buffers(data, offset, payload, size,
                                        summary.geometries - 1u);
            }
            scan_world_tree(data, payload, chunk_end, summary, depth + 1u);
        } else if (tag == kInstance) {
            ++summary.instances;
            // The instance header contains a bounding box followed by an
            // embedded ASCII object name. Search only inside this chunk.
            for (std::size_t cursor = payload; cursor + 6u < chunk_end;
                 ++cursor) {
                if (!printable(data[cursor])) {
                    continue;
                }
                std::size_t finish = cursor;
                while (finish < chunk_end && printable(data[finish])) {
                    ++finish;
                }
                if (finish - cursor >= 6u) {
                    const std::string name(
                        reinterpret_cast<const char*>(data.data() + cursor),
                        finish - cursor);
                    if (name.find("FX_") != std::string::npos ||
                        name.find("BIRD") != std::string::npos ||
                        name.find("BACKDROP") != std::string::npos ||
                        name.find("LIGHT") != std::string::npos) {
                        summary.instance_names.insert(name);
                    }
                }
                cursor = finish;
            }
        } else if (tag == kMeshRef) {
            ++summary.mesh_refs;
        } else if (tag == kVertex) {
            ++summary.vertex_buffers;
        } else if (tag == kIndex) {
            ++summary.index_buffers;
        } else if (tag == kExtraVertex) {
            ++summary.extra_vertex_buffers;
        } else if (tag == kMaterial) {
            const std::string material = printable_run(data, payload, size);
            if (!material.empty()) {
                summary.materials.insert(material);
            }
        }
        offset = chunk_end;
    }
}

void analyze_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    Bytes data((std::istreambuf_iterator<char>(input)),
               std::istreambuf_iterator<char>());
    std::cout << "\n=== " << path << " ===\n"
              << "bytes: " << data.size() << "\n";
    if (data.empty()) {
        std::cout << "status: EMPTY_OR_UNREADABLE\n";
        return;
    }
    std::cout << "head: ";
    for (std::size_t i = 0; i < std::min<std::size_t>(16u, data.size()); ++i) {
        std::cout << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<unsigned>(data[i]) << ' ';
    }
    std::cout << std::dec << std::setfill(' ') << "\n";

    if (data.size() >= 16u && data[0] == 'J' && data[1] == 'D' &&
        data[2] == 'L' && data[3] == 'Z') {
        std::cout << "format: JDLZ version=0x" << std::hex
                  << static_cast<unsigned>(data[4]) << " output=0x"
                  << u32(data, 8u) << " compressed=0x" << u32(data, 12u)
                  << std::dec << "\n";
        return;
    }

    if (data.size() >= 0x90u && u32(data, 0u) == kWorldRoot) {
        WorldSummary summary;
        // Standalone platform BINs place the manifest size at 0xb4 and the
        // instance tree immediately after it. StreamL2RA roots carry the
        // same hierarchy behind an eight-byte prefix and put a marker chunk
        // at the end of the world metadata before the instance group. Accept
        // both layouts so the probe can inspect an extracted stream sector
        // without changing the bounded tree walker.
        const bool stream_root = data.size() >= 0x20u &&
            u32(data, 0x14u) == 0x80134001u;
        const std::size_t body = stream_root
            ? [&]() {
                  const std::size_t metadata_end =
                      0x1cu + static_cast<std::size_t>(u32(data, 0x18u));
                  return metadata_end >= 8u ? metadata_end - 8u : metadata_end;
              }()
            : 0xB8u + u32(data, 0xB4u);
        const std::size_t root_end = std::min<std::size_t>(
            data.size(), 8u + u32(data, 4u));
        if (body < root_end) {
            scan_world_tree(data, body, root_end, summary);
        }
        const std::size_t tpk = embedded_tpk_offset(data);
        std::set<std::uint32_t> tags;
        count_tags(data, tags);
        std::cout << "format: hierarchical_world_bin\n"
                  << "refs: " << u32(data, 0x2cu)
                  << " manifest_bytes: "
                  << (stream_root ? u32(data, 0x18u) : u32(data, 0xb4u))
                  << " embedded_tpk_offset: 0x" << std::hex << tpk
                  << " tag=0x" << u32(data, tpk) << std::dec << "\n"
                  << "tree: instances=" << summary.instances
                  << " geometries=" << summary.geometries
                  << " mesh_refs=" << summary.mesh_refs
                  << " vertices=" << summary.vertex_buffers
                  << " indices=" << summary.index_buffers
                  << " extra_vertices=" << summary.extra_vertex_buffers << "\n";
        std::cout << "tags_present:";
        for (const auto tag : tags) {
            std::cout << ' ' << tag_name(tag) << "(0x" << std::hex << tag
                      << std::dec << ')';
        }
        std::cout << "\nmaterials:";
        for (const auto& material : summary.materials) {
            std::cout << ' ' << material;
        }
        std::cout << "\ninstances:";
        for (const auto& name : summary.instance_names) {
            std::cout << ' ' << name;
        }
        std::cout << "\n";
        return;
    }

    std::cout << "format: non_world_binary\n";
    std::set<std::string> strings;
    for (std::size_t cursor = 0; cursor + 6u < data.size(); ++cursor) {
        if (!printable(data[cursor])) {
            continue;
        }
        std::size_t finish = cursor;
        while (finish < data.size() && printable(data[finish])) {
            ++finish;
        }
        if (finish - cursor >= 6u) {
            strings.emplace(reinterpret_cast<const char*>(data.data() + cursor),
                            finish - cursor);
        }
        cursor = finish;
    }
    std::cout << "strings:";
    unsigned printed = 0;
    for (const auto& value : strings) {
        if (value.find(".fng") != std::string::npos ||
            value.find(".tpk") != std::string::npos ||
            value.find("Global") != std::string::npos ||
            value.find("JDLZ") != std::string::npos) {
            std::cout << ' ' << value;
            if (++printed >= 80u) {
                break;
            }
        }
    }
    std::cout << "\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]) == "--help") {
        std::cout << "Usage: " << argv[0] << " FILE...\n";
        return argc < 2 ? 2 : 0;
    }
    for (int i = 1; i < argc; ++i) {
        analyze_file(argv[i]);
    }
    return 0;
}
