#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

struct ObjectSection {
    std::size_t payload = 0;
    std::size_t end = 0;
};

struct LayoutObject {
    std::uint32_t source_offset = 0;
    std::uint32_t fob_hash = 0;
    std::uint32_t object_hash = 0;
    std::uint32_t node_id = 0;
    std::uint32_t parent_id = 0;
    std::uint32_t type = 0;
    std::uint32_t resource_index = 0xffffffffu;
    std::uint32_t if_value = 0;
    bool has_if = false;
    bool has_rect = false;
    bool has_world_position = false;
    bool has_world = false;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float scale_x = 1.0f;
    float scale_y = 1.0f;
    float world_x = 0.0f;
    float world_y = 0.0f;
    float world_scale_x = 1.0f;
    float world_scale_y = 1.0f;
};

std::uint16_t u16(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset]) |
           static_cast<std::uint16_t>(data[offset + 1] << 8u);
}

std::uint32_t u32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24u);
}

float f32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    const std::uint32_t bits = u32(data, offset);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool match(const std::vector<std::uint8_t>& data, std::size_t offset,
           const char* text) {
    for (std::size_t i = 0; text[i] != '\0'; ++i) {
        if (offset + i >= data.size() ||
            data[offset + i] != static_cast<std::uint8_t>(text[i])) {
            return false;
        }
    }
    return true;
}

bool field(const std::vector<std::uint8_t>& data, std::size_t begin,
           std::size_t end, std::size_t offset, const char* tag,
           std::uint16_t& size) {
    if (offset < begin || offset + 4 > end || !match(data, offset, tag)) {
        return false;
    }
    size = u16(data, offset + 2);
    return size <= end - offset - 4;
}

bool field_payload(const std::vector<std::uint8_t>& data, std::size_t begin,
                   std::size_t end, const char* tag, std::size_t& payload,
                   std::uint16_t& size) {
    for (std::size_t offset = begin; offset + 8 <= end; ++offset) {
        if (field(data, begin, end, offset, tag, size)) {
            payload = offset + 4;
            return true;
        }
    }
    return false;
}

bool field_u32(const std::vector<std::uint8_t>& data, std::size_t begin,
               std::size_t end, const char* tag, std::uint32_t& value) {
    std::size_t payload = 0;
    std::uint16_t size = 0;
    if (!field_payload(data, begin, end, tag, payload, size) || size < 4) {
        return false;
    }
    value = u32(data, payload);
    return true;
}

bool sad_rect(const std::vector<std::uint8_t>& data, std::size_t begin,
              std::size_t end, LayoutObject& object) {
    for (std::size_t offset = begin; offset + 72 <= end; ++offset) {
        if (!match(data, offset, "SAD")) {
            continue;
        }
        object.x = f32(data, offset + 0x20);
        object.y = f32(data, offset + 0x24);
        object.width = f32(data, offset + 0x28);
        object.height = f32(data, offset + 0x2c);
        object.scale_x = f32(data, offset + 0x3c);
        object.scale_y = f32(data, offset + 0x40);
        if (!std::isfinite(object.scale_x) || object.scale_x <= 0.0f) {
            object.scale_x = 1.0f;
        }
        if (!std::isfinite(object.scale_y) || object.scale_y <= 0.0f) {
            object.scale_y = 1.0f;
        }
        object.has_rect = std::isfinite(object.x) && std::isfinite(object.y) &&
                          std::isfinite(object.width) &&
                          std::isfinite(object.height);
        return object.has_rect;
    }
    return false;
}

bool object_section(const std::vector<std::uint8_t>& data,
                    ObjectSection& section) {
    for (std::size_t offset = 0; offset + 8 <= data.size(); ++offset) {
        if (!match(data, offset, "Obj") || data[offset + 3] != 0xccu) {
            continue;
        }
        const std::uint32_t size = u32(data, offset + 4);
        if (size <= data.size() - offset - 8) {
            section.payload = offset + 8;
            section.end = section.payload + size;
            return true;
        }
    }
    return false;
}

std::uint32_t find_object(const std::vector<LayoutObject>& objects,
                          std::uint32_t id) {
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const LayoutObject& object = objects[i];
        if (object.object_hash == id || object.fob_hash == id ||
            object.node_id == id) {
            return static_cast<std::uint32_t>(i);
        }
    }
    return 0xffffffffu;
}

void resolve_world_rects(std::vector<LayoutObject>& objects) {
    for (std::size_t i = 0; i < objects.size(); ++i) {
        LayoutObject& object = objects[i];
        const bool own_position = object.has_rect &&
            std::isfinite(object.x) && std::isfinite(object.y) &&
            std::fabs(object.x) <= 8192.0f &&
            std::fabs(object.y) <= 8192.0f;
        if (!own_position && object.parent_id == 0) {
            continue;
        }
        object.world_x = own_position ? object.x : 0.0f;
        object.world_y = own_position ? object.y : 0.0f;
        object.world_scale_x = object.scale_x;
        object.world_scale_y = object.scale_y;
        bool visited[256]{};
        std::uint32_t parent_id = object.parent_id;
        for (std::size_t depth = 0; depth < objects.size(); ++depth) {
            const std::uint32_t parent = find_object(objects, parent_id);
            if (parent == 0xffffffffu || parent >= objects.size() ||
                visited[parent]) {
                break;
            }
            visited[parent] = true;
            const LayoutObject& parent_object = objects[parent];
            if (parent_object.has_rect &&
                std::isfinite(parent_object.x) &&
                std::isfinite(parent_object.y)) {
                object.world_x += parent_object.x;
                object.world_y += parent_object.y;
                object.world_scale_x *= parent_object.scale_x;
                object.world_scale_y *= parent_object.scale_y;
            }
            parent_id = objects[parent].parent_id;
        }
        object.has_world_position = true;
        object.has_world = object.width > 0.0f && object.height > 0.0f;
    }
}

void print_states(const std::vector<std::uint8_t>& data,
                  const ObjectSection& section,
                  const std::vector<LayoutObject>& objects) {
    std::size_t state_index = 0;
    for (std::size_t offset = section.payload; offset + 8 <= section.end;
         ++offset) {
        if (!match(data, offset, "Scrp")) {
            continue;
        }
        const std::uint32_t size = u32(data, offset + 4);
        const std::size_t payload = offset + 8;
        if (size == 0 || size > section.end - payload) {
            continue;
        }
        const std::size_t end = payload + size;
        std::uint32_t target = 0;
        std::uint32_t flags = 0;
        std::uint32_t transition = 0;
        std::size_t sh_payload = 0;
        std::uint16_t sh_size = 0;
        const bool has_target = field_payload(data, payload, end, "Sh",
                                               sh_payload, sh_size) &&
                                sh_size >= 4;
        if (has_target) {
            target = u32(data, sh_payload);
        }
        const std::size_t variant_offset = has_target && sh_size >= 16
            ? sh_payload + sh_size - 4 : 0;
        std::size_t fi_payload = 0;
        std::uint16_t fi_size = 0;
        const bool has_fi = field_payload(data, payload, end, "FI",
                                           fi_payload, fi_size) &&
                            fi_size >= 4 && (fi_size % 4u) == 0;
        const bool has_flags = has_fi && field_u32(data, payload, end,
                                                    "FI", flags);
        const bool has_transition = field_u32(data, payload, end, "To",
                                              transition);
        const std::uint32_t object_index = has_target
            ? find_object(objects, target) : 0xffffffffu;
        std::cout << "state_map: index=" << state_index++
                  << " record_offset=0x" << std::hex << offset
                  << " record_size=0x" << size << std::dec
                  << " offset=0x" << std::hex << offset << std::dec
                  << " target=0x" << std::hex << std::setw(8)
                  << std::setfill('0') << target << std::dec
                  << " variant=" << (variant_offset ? u32(data, variant_offset) : 0)
                  << " flags=0x" << std::hex << std::setw(8)
                  << std::setfill('0') << flags << std::dec
                  << " visible_candidate="
                  << (has_flags && ((flags & 0x80000000u) == 0))
                  << " object=" << object_index;
        if (has_fi) {
            std::cout << " fi_words=" << (fi_size / 4u) << " [";
            for (std::size_t word = 0; word < fi_size / 4u; ++word) {
                if (word != 0) {
                    std::cout << ",";
                }
                std::cout << "0x" << std::hex << std::setw(8)
                          << std::setfill('0') << u32(data, fi_payload +
                                                       word * 4u)
                          << std::dec;
            }
            std::cout << "]";
        }
        if (has_transition) {
            std::cout << " to=0x" << std::hex << transition << std::dec;
        }

        std::size_t kd_payload = 0;
        std::uint16_t kd_size = 0;
        bool rect = false;
        float rx = 0.0f;
        float ry = 0.0f;
        float rw = 0.0f;
        float rh = 0.0f;
        if (field_payload(data, payload, end, "Kd", kd_payload, kd_size)) {
            for (std::size_t i = 0; i + 16 <= kd_size; i += 4) {
                rx = f32(data, kd_payload + i + 0);
                ry = f32(data, kd_payload + i + 4);
                rw = f32(data, kd_payload + i + 8);
                rh = f32(data, kd_payload + i + 12);
                if (std::isfinite(rx) && std::isfinite(ry) &&
                    std::isfinite(rw) && std::isfinite(rh) &&
                    std::fabs(rx) < 8192.0f && std::fabs(ry) < 8192.0f &&
                    rw > 0.5f && rh > 0.5f && rw <= 4096.0f &&
                    rh <= 4096.0f) {
                    rect = true;
                    break;
                }
            }
        }
        if (rect) {
            std::cout << std::fixed << std::setprecision(1)
                      << " rect_candidate=(" << rx << "," << ry << ","
                      << rw << "," << rh << ")" << std::defaultfloat;
        }
        std::cout << "\n";
        offset = end - 1;
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        std::cout << "Usage: " << argv[0] << " FILE.fng\n"
                  << "Prints FEng object hierarchy, candidate world layout "
                     "and Scrp visibility states.\n";
        return argc > 1 ? 0 : 2;
    }
    std::ifstream input(argv[1], std::ios::binary);
    if (!input) {
        std::cerr << "error: cannot read " << argv[1] << "\n";
        return 1;
    }
    std::vector<std::uint8_t> data(std::istreambuf_iterator<char>(input), {});
    if (data.size() < 8 || !match(data, 0, "FEn")) {
        std::cerr << "error: not an FEng file\n";
        return 1;
    }
    ObjectSection section;
    if (!object_section(data, section)) {
        std::cerr << "error: Obj section not found\n";
        return 1;
    }
    std::vector<LayoutObject> objects;
    for (std::size_t offset = section.payload; offset + 16 <= section.end;
         ++offset) {
        if (!match(data, offset, "FOb") ||
            !match(data, offset + 8, "ObjD")) {
            continue;
        }
        const std::uint32_t size = u32(data, offset + 12);
        const std::size_t payload = offset + 16;
        if (size > section.end - payload) {
            continue;
        }
        LayoutObject object;
                object.source_offset = static_cast<std::uint32_t>(offset);
                object.fob_hash = u32(data, offset + 3);
        field_u32(data, payload, payload + size, "Oh", object.object_hash);
        if (!field_u32(data, payload, payload + size, "OP", object.node_id)) {
            object.node_id = object.fob_hash;
        }
        field_u32(data, payload, payload + size, "PA", object.parent_id);
        std::size_t op_payload = 0;
        std::uint16_t op_size = 0;
        if (field_payload(data, payload, payload + size, "OP",
                          op_payload, op_size) && op_size >= 16) {
            object.resource_index = u32(data, op_payload + 12);
        }
        object.has_if = field_u32(data, payload, payload + size, "If",
                                  object.if_value);
        field_u32(data, payload, payload + size, "Ot", object.type);
        sad_rect(data, payload, payload + size, object);
        objects.push_back(object);
        offset = payload + size - 1;
    }

    resolve_world_rects(objects);
    float min_x = 0.0f;
    float min_y = 0.0f;
    float max_x = 0.0f;
    float max_y = 0.0f;
    bool bounds = false;
    for (const LayoutObject& object : objects) {
        if (!object.has_world_position) {
            continue;
        }
        const float right = object.world_x + object.width + 320.0f;
        const float bottom = object.world_y + object.height + 240.0f;
        const float left = object.world_x + 320.0f;
        const float top = object.world_y + 240.0f;
        if (!bounds) {
            min_x = left;
            min_y = top;
            max_x = right;
            max_y = bottom;
            bounds = true;
        } else {
            min_x = std::min(min_x, left);
            min_y = std::min(min_y, top);
            max_x = std::max(max_x, right);
            max_y = std::max(max_y, bottom);
        }
    }
    std::cout << "objects: " << objects.size() << "\n"
              << "layout_bounds: valid=" << bounds;
    if (bounds) {
        std::cout << std::fixed << std::setprecision(1)
                  << " canvas=(" << min_x << "," << min_y << ")-("
                  << max_x << "," << max_y << ")" << std::defaultfloat;
    }
    std::cout << "\n";
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const LayoutObject& object = objects[i];
        std::cout << "layout_object: index=" << i
                  << " offset=0x" << std::hex << object.source_offset
                  << std::dec
                  << " fob=0x" << std::hex << object.fob_hash
                  << " oh=0x" << object.object_hash
                  << " node=0x" << object.node_id
                  << " parent=0x" << object.parent_id << std::dec
                  << " type=" << object.type
                  << " resource=";
        if (object.resource_index == 0xffffffffu) {
            std::cout << "none";
        } else {
            std::cout << object.resource_index;
        }
        if (object.has_if) {
            std::cout << " if=0x" << std::hex << object.if_value << std::dec
                      << " visible_candidate=" << (object.if_value != 0);
        }
        if (object.has_rect) {
            std::cout << std::fixed << std::setprecision(1)
                      << " local=(" << object.x << "," << object.y << ","
                      << object.width << "," << object.height << ")"
                      << " scale=(" << object.scale_x << ","
                      << object.scale_y << ")";
            if (object.has_world_position) {
                std::cout << " world=(" << object.world_x << ","
                          << object.world_y << ")";
                std::cout << " canvas=(" << object.world_x + 320.0f << ","
                          << object.world_y + 240.0f << ")"
                          << " world_scale=(" << object.world_scale_x << ","
                          << object.world_scale_y << ")";
                if (object.has_world) {
                    std::cout << " [rect]";
                } else {
                    std::cout << " [position-only]";
                }
            }
            std::cout << std::defaultfloat;
        }
        std::cout << "\n";
    }
    print_states(data, section, objects);
    return 0;
}
