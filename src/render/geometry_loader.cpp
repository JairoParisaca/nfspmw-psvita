#include "nfsmw/render/frontend_renderer.hpp"
#include "nfsmw/platform/file.hpp"
#include <cmath>
#include <algorithm>
#include <cstring>
#include <initializer_list>
namespace nfsmw::render {
std::uint32_t FrontendRenderer::menu_car_u32(std::size_t offset) {
    if (offset + sizeof(std::uint32_t) > menu_car_scene.geometry_size) {
        return 0;
    }
    return static_cast<std::uint32_t>(menu_car_geometry[offset]) |
           (static_cast<std::uint32_t>(menu_car_geometry[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(menu_car_geometry[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(menu_car_geometry[offset + 3]) << 24u);
}


float FrontendRenderer::menu_car_f32(std::size_t offset) {
    const std::uint32_t bits = menu_car_u32(offset);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}


bool FrontendRenderer::menu_car_vertex_stream_plausible(std::size_t offset,
                                      std::size_t byte_count,
                                      std::size_t stride) {
    if (stride < 12u || byte_count < stride || byte_count % stride != 0u ||
        offset > menu_car_scene.geometry_size ||
        byte_count > menu_car_scene.geometry_size - offset) {
        return false;
    }

    auto plausible_position = [](float x, float y, float z) {
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
               std::fabs(x) < 20000.0f && std::fabs(y) < 20000.0f &&
               std::fabs(z) < 20000.0f;
    };
    if (!plausible_position(menu_car_f32(offset),
                            menu_car_f32(offset + 4u),
                            menu_car_f32(offset + 8u))) {
        return false;
    }
    return byte_count < stride * 2u ||
           plausible_position(menu_car_f32(offset + stride),
                              menu_car_f32(offset + stride + 4u),
                              menu_car_f32(offset + stride + 8u));
}


bool FrontendRenderer::menu_car_simple_vertex_stream_plausible(std::size_t offset,
                                             std::size_t byte_count) {
    return menu_car_vertex_stream_plausible(offset, byte_count, 36u);
}


bool FrontendRenderer::is_menu_car_geometry_chunk(std::uint32_t id) {
    const std::uint32_t prefix = id & 0x7fffff00u;
    return prefix == 0x00134000u || prefix == 0x00134100u ||
           prefix == 0x00134900u || prefix == 0x00134b00u ||
           prefix == 0x00134c00u || prefix == 0x00131600u ||
           prefix == 0x00139600u || prefix == 0x0013d200u ||
           prefix == 0x0013f500u;
}


bool FrontendRenderer::copy_world_material_name(const std::uint8_t* data, std::size_t size,
                              char* destination, std::size_t capacity) {
    if (data == nullptr || destination == nullptr || capacity < 2u) {
        return false;
    }
    destination[0] = '\0';

    // 0x00134C02 payloads are ASCII descriptors. They may have a short
    // alignment prefix and a trailing 0x10 marker, so keep only the first
    // printable run instead of treating the complete payload as a C string.
    std::size_t begin = 0;
    while (begin < size && (data[begin] < 0x20u || data[begin] > 0x7eu)) {
        ++begin;
    }
    if (begin == size) {
        return false;
    }
    std::size_t length = 0;
    while (begin + length < size && data[begin + length] >= 0x20u &&
           data[begin + length] <= 0x7eu) {
        ++length;
    }
    if (length == 0u) {
        return false;
    }
    if (length >= capacity) {
        length = capacity - 1u;
    }
    std::memcpy(destination, data + begin, length);
    destination[length] = '\0';
    return true;
}


bool FrontendRenderer::world_chunk_bounds(std::size_t offset, std::size_t end,
                        std::uint32_t size) {
    return offset <= end && end - offset >= 8u &&
           static_cast<std::size_t>(size) <= end - offset - 8u;
}


bool FrontendRenderer::world_padding_11(const std::uint8_t* data, std::size_t size) {
    if (data == nullptr || size < 8u) {
        return false;
    }
    for (std::size_t i = 0; i < 8u; ++i) {
        if (data[i] != 0x11u) {
            return false;
        }
    }
    return true;
}


std::size_t FrontendRenderer::world_padding_11_length(const std::uint8_t* data,
                                    std::size_t size) {
    if (data == nullptr) {
        return 0u;
    }
    std::size_t length = 0u;
    while (length + 4u <= size && data[length] == 0x11u &&
           data[length + 1u] == 0x11u && data[length + 2u] == 0x11u &&
           data[length + 3u] == 0x11u) {
        length += 4u;
    }
    return length;
}


bool FrontendRenderer::world_descriptor_flags(std::uint32_t flags) {
    return flags == 0x00004000u || flags == 0x00224000u ||
           flags == 0x002a4000u || flags == 0x00004180u;
}


void FrontendRenderer::add_menu_car_mesh(MenuCarScene& scene, const MenuCarMesh& mesh) {
    const char* mat = mesh.material_name;
    if (std::strstr(mat, "SKY") || std::strstr(mat, "SHADOW") ||
        std::strstr(mat, "LIGHTRAY") || std::strstr(mat, "DAMAGE") ||
        std::strstr(mat, "COLLISION") ||
        std::strstr(mat, "BLINKING") || std::strstr(mat, "TRANSPARENT") ||
        std::strstr(mat, "iHAVENOCLUE") || std::strstr(mat, "Shadow_test")) {
        return; // Omitir esta malla para que no tape la cÃ¡mara ni deforme el coche
    }
    if (scene.mesh_count >= kMaxMenuCarMeshes || mesh.index_count < 3 ||
        mesh.vertex_count == 0 ||
        static_cast<std::size_t>(mesh.index_offset) +
                static_cast<std::size_t>(mesh.index_count) * 2u >
            scene.geometry_size ||
        static_cast<std::size_t>(mesh.vertex_offset) +
                static_cast<std::size_t>(mesh.vertex_count) *
                    mesh.vertex_stride >
            scene.geometry_size) {
        return;
    }
    scene.meshes[scene.mesh_count++] = mesh;
    for (std::uint32_t vertex = 0; vertex < mesh.vertex_count; ++vertex) {
        const std::size_t offset = static_cast<std::size_t>(mesh.vertex_offset) +
                                   static_cast<std::size_t>(vertex) *
                                       mesh.vertex_stride;
        const float x = menu_car_f32(offset);
        const float y = menu_car_f32(offset + 4u);
        const float z = menu_car_f32(offset + 8u);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
            continue;
        }
        if (!scene.bounds_initialized) {
            scene.min_x = scene.max_x = x;
            scene.min_y = scene.max_y = y;
            scene.min_z = scene.max_z = z;
            scene.bounds_initialized = true;
        } else {
            scene.min_x = x < scene.min_x ? x : scene.min_x;
            scene.min_y = y < scene.min_y ? y : scene.min_y;
            scene.min_z = z < scene.min_z ? z : scene.min_z;
            scene.max_x = x > scene.max_x ? x : scene.max_x;
            scene.max_y = y > scene.max_y ? y : scene.max_y;
            scene.max_z = z > scene.max_z ? z : scene.max_z;
        }
    }
}


bool FrontendRenderer::load_menu_geometry_scene(const char* relative_path) {
    if (menu_car_scene.load_attempted) {
        return menu_car_scene.loaded;
    }
    menu_car_scene.load_attempted = true;

    char path[128]{};
    if (!nfsmw::assets::resolve_data_path(relative_path, path, sizeof(path))) {
        return false;
    }
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    const std::int64_t file_end = nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekEnd);
    if (file_end <= 0 ||
        static_cast<std::uint64_t>(file_end) > kMenuCarGeometryCapacity) {
        nfsmw::platform::close_file(file);
        return false;
    }
    menu_car_scene.geometry_size = static_cast<std::size_t>(file_end);
    if (nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekSet) < 0 ||
        nfsmw::platform::read_file(file, menu_car_geometry,
                  static_cast<unsigned>(menu_car_scene.geometry_size)) !=
            static_cast<int>(menu_car_scene.geometry_size)) {
        nfsmw::platform::close_file(file);
        menu_car_scene.geometry_size = 0;
        return false;
    }
    nfsmw::platform::close_file(file);

    // PlatformCrib/CAR_LOT/SAFEHOUSE use a hierarchical world container,
    // not the flat 0x134B chunk stream used by the BMW GEOMETRY.BIN. Its
    // root is 0x80134000 and every child must be advanced by 8 + size.
    // Dispatch this format before the legacy scanner so it cannot become
    // desynchronised by interpreting the fixed header as a BPACK.
    if (menu_car_u32(0) == kWorldRootTag) {
        const std::uint32_t root_size = menu_car_u32(4);
        const std::size_t root_payload = 8u;
        const std::size_t root_end = root_payload + root_size;
        const bool stream_world_layout =
            menu_car_scene.geometry_size >= 0x20u &&
            menu_car_u32(0x14u) == 0x80134001u;
        const bool stream_world_extended_layout =
            menu_car_scene.geometry_size >= 0x24u &&
            menu_car_u32(0x18u) == 0x80134001u;
        const bool standalone_world_layout =
            menu_car_scene.geometry_size >= 0xB8u &&
            menu_car_u32(0xB0u) == 0x00134003u;
        if (root_end <= menu_car_scene.geometry_size &&
            (stream_world_layout || stream_world_extended_layout ||
             standalone_world_layout)) {
            // Standalone BINs store the manifest at 0xb4. StreamL2RA roots
            // carry the same object groups after a world-meta chunk at 0x1c
            // and finish that metadata with an 0x80134008 marker. Supporting
            // both lets the host converter and Vita menu share this loader.
            const std::size_t body_start = stream_world_layout
                ? (0x1cu + menu_car_u32(0x18u) >= 8u
                       ? 0x1cu + menu_car_u32(0x18u) - 8u
                       : 0x1cu)
                : stream_world_extended_layout
                ? (0x20u + menu_car_u32(0x1cu) >= 8u
                       ? 0x20u + menu_car_u32(0x1cu) - 8u
                       : 0x20u)
                : 0xB8u + menu_car_u32(0xB4u);
            const std::size_t body_end =
                std::min(root_end, menu_car_scene.geometry_size);

              // One world group contains one instance header, an ID reference,
              // and a 0x80134100 geometry block. The instance's name and
              // manifest ID are not needed by the rasterizer, but each
              // geometry block carries a 0x00134C02 material descriptor. Keep
              // that real name with the mesh so the embedded PlatformCrib TPK
              // can be selected per object.
            for (std::size_t group = body_start;
                 group + 8u <= body_end;) {
                const std::uint32_t group_tag = menu_car_u32(group);
                const std::uint32_t group_size = menu_car_u32(group + 4u);
                if (!world_chunk_bounds(group, body_end, group_size)) {
                    break;
                }
                const std::size_t group_payload = group + 8u;
                const std::size_t group_end = group_payload + group_size;
                if (group_tag == kWorldInstanceGroupTag) {
                    for (std::size_t instance = group_payload;
                         instance + 8u <= group_end;) {
                        const std::uint32_t instance_tag =
                            menu_car_u32(instance);
                        const std::uint32_t instance_size =
                            menu_car_u32(instance + 4u);
                        if (!world_chunk_bounds(instance, group_end,
                                                instance_size)) {
                            break;
                        }
                        const std::size_t instance_payload = instance + 8u;
                        const std::size_t instance_end =
                            instance_payload + instance_size;
                        if (instance_tag == kWorldGeometryTag) {
                            WorldSubmeshDescriptor descriptors[
                                kMaxWorldDescriptors]{};
                            unsigned descriptor_count = 0u;
                            WorldVertexStream streams[kMaxWorldVertexStreams]{};
                            unsigned stream_count = 0u;
                            char material_names[kMaxWorldDescriptors][25]{};
                            unsigned material_count = 0u;
                            std::size_t index_offset = 0u;
                            std::size_t index_bytes = 0u;

                            for (std::size_t mesh = instance_payload;
                                 mesh + 8u <= instance_end;) {
                                const std::uint32_t mesh_tag =
                                    menu_car_u32(mesh);
                                const std::uint32_t mesh_size =
                                    menu_car_u32(mesh + 4u);
                                if (!world_chunk_bounds(mesh, instance_end,
                                                        mesh_size)) {
                                    break;
                                }
                                const std::size_t mesh_payload = mesh + 8u;
                                if (mesh_tag == kWorldVertexBufferTag &&
                                    mesh_size >= 8u + 0x68u &&
                                    world_padding_11(
                                        menu_car_geometry + mesh_payload,
                                        mesh_size) &&
                                    world_descriptor_flags(
                                        menu_car_u32(mesh_payload + 0x40u))) {
                                    // 0x00134B02 is the descriptor table for
                                    // world geometry. The first record begins
                                    // after exactly eight 0x11 bytes and each
                                    // record is 0x68 bytes. The first record's
                                    // render flags are checked against the
                                    // values observed in all 15 original
                                    // PlatformCrib geometry blocks.
                                    const std::size_t descriptor_bytes =
                                        mesh_size - 8u;
                                    if (descriptor_bytes % 0x68u == 0u) {
                                        const unsigned count = static_cast<
                                            unsigned>(descriptor_bytes / 0x68u);
                                        const unsigned limit =
                                            count < kMaxWorldDescriptors
                                                ? count : kMaxWorldDescriptors;
                                        for (unsigned i = 0u; i < limit; ++i) {
                                            const std::size_t descriptor =
                                                mesh_payload + 8u +
                                                static_cast<std::size_t>(i) *
                                                    0x68u;
                                            const std::uint32_t flags =
                                                menu_car_u32(descriptor + 0x38u);
                                            const std::uint32_t vertices =
                                                menu_car_u32(descriptor + 0x3cu);
                                            const std::uint32_t triangles =
                                                menu_car_u32(descriptor + 0x40u);
                                            const std::uint32_t indices =
                                                menu_car_u32(descriptor + 0x5cu);
                                            if (!world_descriptor_flags(flags) ||
                                                vertices == 0u || triangles == 0u ||
                                                indices != triangles * 3u) {
                                                continue;
                                            }
                                            WorldSubmeshDescriptor& output =
                                                descriptors[descriptor_count++];
                                            output.vertex_count = vertices;
                                            output.triangle_count = triangles;
                                            output.index_offset =
                                                menu_car_u32(descriptor + 0x44u);
                                            output.index_count = indices;
                                            output.render_flags = flags;
                                            output.material_index =
                                                menu_car_u32(descriptor + 0x30u);
                                            output.stream_index =
                                                menu_car_u32(descriptor + 0x34u);
                                            output.vertex_offset =
                                                menu_car_u32(descriptor + 0x48u);
                                        }
                                    }
                                } else if (mesh_tag ==
                                               kWorldExtraVertexBufferTag &&
                                           mesh_size >= 36u) {
                                     // Keep the raw stream until the
                                     // descriptor group is known. Divisibility
                                     // by 36 alone is not enough: the same
                                     // payload can also be divisible by 12,
                                     // 32, 40, 48 or 64, and some 4B01 blocks
                                     // are normal/auxiliary streams.
                                     const std::size_t prefix =
                                         world_padding_11_length(
                                             menu_car_geometry + mesh_payload,
                                            mesh_size);
                                    const std::size_t bytes =
                                        mesh_size >= prefix
                                            ? mesh_size - prefix : 0u;
                                     if (stream_count < kMaxWorldVertexStreams &&
                                         bytes >= 12u) {
                                         WorldVertexStream& stream =
                                             streams[stream_count++];
                                         stream.offset = mesh_payload + prefix;
                                         stream.byte_count = bytes;
                                     }
                                } else if (mesh_tag == kWorldIndexBufferTag &&
                                           mesh_size > 0u) {
                                    const std::size_t prefix =
                                        world_padding_11(
                                            menu_car_geometry + mesh_payload,
                                            mesh_size) ? 8u : 0u;
                                    if (mesh_size >= prefix &&
                                        ((mesh_size - prefix) % 2u) == 0u) {
                                        index_offset = mesh_payload + prefix;
                                        index_bytes = mesh_size - prefix;
                                    }
                                } else if (mesh_tag == kWorldMaterialTag &&
                                           material_count <
                                               kMaxWorldDescriptors) {
                                    (void)copy_world_material_name(
                                        menu_car_geometry + mesh_payload,
                                        mesh_size,
                                        material_names[material_count],
                                        sizeof(material_names[material_count]));
                                    if (material_names[material_count][0] != '\0') {
                                        ++material_count;
                                    }
                                }
                                mesh = mesh_payload + mesh_size;
                            }

                            if (descriptor_count != 0u && index_bytes != 0u) {
                                auto descriptor_index_min =
                                    [&](const WorldSubmeshDescriptor& desc,
                                        std::uint32_t& minimum) {
                                        const std::size_t begin =
                                            static_cast<std::size_t>(
                                                desc.index_offset) * 2u;
                                        const std::size_t bytes =
                                            static_cast<std::size_t>(
                                                desc.index_count) * 2u;
                                        if (begin > index_bytes ||
                                            bytes > index_bytes - begin ||
                                            desc.index_count == 0u) {
                                            return false;
                                        }
                                        minimum = 0xffffu;
                                        for (std::size_t cursor = begin;
                                             cursor < begin + bytes;
                                             cursor += 2u) {
                                            const std::uint32_t value =
                                                static_cast<std::uint32_t>(
                                                    menu_car_geometry[
                                                        index_offset + cursor] |
                                                    (static_cast<std::uint32_t>(
                                                         menu_car_geometry[
                                                             index_offset +
                                                             cursor + 1u])
                                                     << 8u));
                                            minimum = value < minimum ? value
                                                                      : minimum;
                                        }
                                        return minimum != 0xffffu;
                                    };

                                // An index range whose minimum is zero starts
                                // a local vertex group. Later ranges in that
                                // group use the accumulated vertex base. This
                                // is directly observable in PlatformCrib: the
                                // first group is 299 vertices, the next 357,
                                // etc. Match the group size to a validated
                                // 36-byte stream before creating draw meshes.
                                unsigned group_start = 0u;
                                while (group_start < descriptor_count) {
                                    unsigned group_end = group_start + 1u;
                                    std::uint32_t group_vertices =
                                        descriptors[group_start].vertex_count;
                                    while (group_end < descriptor_count) {
                                        const WorldSubmeshDescriptor& next =
                                            descriptors[group_end];
                                        std::uint32_t minimum = 0xffffu;
                                        if (!descriptor_index_min(next, minimum)) {
                                            break;
                                        }
                                        if (minimum == 0u) {
                                            break;
                                        }
                                        group_vertices += next.vertex_count;
                                        ++group_end;
                                    }

                                     WorldVertexStream* stream = nullptr;
                                     for (unsigned stream_index = 0u;
                                          stream_index < stream_count;
                                          ++stream_index) {
                                         if (streams[stream_index].used) {
                                             continue;
                                         }
                                         for (const std::size_t candidate :
                                              {36u, 32u, 40u, 48u, 64u}) {
                                             if (streams[stream_index].byte_count %
                                                     candidate != 0u ||
                                                 streams[stream_index].byte_count /
                                                     candidate != group_vertices ||
                                                 !menu_car_vertex_stream_plausible(
                                                     streams[stream_index].offset,
                                                     streams[stream_index].byte_count,
                                                     candidate)) {
                                                 continue;
                                             }
                                             streams[stream_index].vertex_count =
                                                 group_vertices;
                                             streams[stream_index].vertex_stride =
                                                 static_cast<std::uint32_t>(candidate);
                                             stream = &streams[stream_index];
                                             break;
                                         }
                                         if (stream != nullptr) {
                                             break;
                                         }
                                     }
                                    if (stream != nullptr) {
                                        stream->used = true;
                                        for (unsigned descriptor_index = group_start;
                                             descriptor_index < group_end;
                                             ++descriptor_index) {
                                            const WorldSubmeshDescriptor& desc =
                                                descriptors[descriptor_index];
                                            if (static_cast<std::size_t>(desc.index_offset) *
                                                    2u +
                                                    static_cast<std::size_t>(
                                                        desc.index_count) * 2u >
                                                index_bytes) {
                                                continue;
                                            }
                                            MenuCarMesh world_mesh;
                                            world_mesh.vertex_offset =
                                                static_cast<std::uint32_t>(
                                                    stream->offset);
                                             world_mesh.vertex_count =
                                                 stream->vertex_count;
                                             world_mesh.vertex_stride =
                                                 stream->vertex_stride;
                                            world_mesh.index_offset =
                                                static_cast<std::uint32_t>(
                                                    index_offset +
                                                    static_cast<std::size_t>(
                                                        desc.index_offset) * 2u);
                                            world_mesh.index_count =
                                                desc.index_count;
                                            const unsigned material_index =
                                                desc.material_index < material_count
                                                    ? desc.material_index
                                                    : descriptor_index;
                                            if (material_index < material_count) {
                                                std::memcpy(
                                                    world_mesh.material_name,
                                                    material_names[material_index],
                                                    sizeof(world_mesh.material_name));
                                            }
                                            add_menu_car_mesh(menu_car_scene,
                                                              world_mesh);
                                        }
                                    }
                                    group_start = group_end;
                                }
                            }
                        }
                        instance = instance_payload + instance_size;
                    }
                }
                group = group_payload + group_size;
            }
            menu_car_scene.loaded = menu_car_scene.mesh_count != 0;
            return menu_car_scene.loaded;
        }
    }

    // The PC car files use the same 0x68-byte descriptor records as the
    // verified frontend worlds, but they are laid out inside independent
    // 0x80134100 geometry blocks. The old loader stopped at the first 4B01
    // stream and therefore discarded most materials and submeshes. Parse one
    // geometry block at a time, match the complete vertex stream against the
    // descriptor vertex total, and emit one draw mesh per descriptor.
    // El motor de EA Black Box entrelaza mÃºltiples buffers (Stream 0 principal, Stream 1 sombras).
    // Usamos un array de streams para evitar que los buffers auxiliares sobrescriban la geometrÃ­a real.
    auto parse_car_geometry = [&](std::size_t payload, std::size_t size) {
        const std::size_t end = payload + size;
        struct CarDescriptor {
            std::uint32_t vertex_count = 0u;
            std::uint32_t triangle_count = 0u;
            std::uint32_t index_offset = 0u;
            std::uint32_t index_count = 0u;
            std::uint32_t render_flags = 0u;
            std::uint32_t material_index = 0u;
            std::uint32_t stream_index = 0u;
            std::uint32_t vertex_offset = 0u;
        } descriptors[kMaxWorldDescriptors]{};
        unsigned descriptor_count = 0u;
        char materials[kMaxWorldDescriptors][25]{};
        unsigned material_count = 0u;
        std::size_t index_base = 0u;
        std::size_t index_bytes = 0u;
        
        // Almacenamiento seguro de mÃºltiples flujos de vÃ©rtices
        WorldVertexStream streams[kMaxWorldVertexStreams]{};
        unsigned stream_count = 0u;

        for (std::size_t chunk = payload; chunk + 8u <= end;) {
            const std::uint32_t tag = menu_car_u32(chunk);
            const std::uint32_t chunk_size = menu_car_u32(chunk + 4u);
            if (!world_chunk_bounds(chunk, end, chunk_size)) {
                break;
            }
            const std::size_t chunk_payload = chunk + 8u;
            if (tag == kWorldVertexBufferTag && chunk_size >= 8u + 0x68u &&
                world_padding_11(menu_car_geometry + chunk_payload, chunk_size)) {
                const std::size_t descriptor_bytes = chunk_size - 8u;
                if (descriptor_bytes % 0x68u == 0u) {
                    const unsigned count = static_cast<unsigned>(descriptor_bytes / 0x68u);
                    const unsigned limit = count < kMaxWorldDescriptors ? count : kMaxWorldDescriptors;
                    for (unsigned i = 0u; i < limit; ++i) {
                        const std::size_t descriptor = chunk_payload + 8u + static_cast<std::size_t>(i) * 0x68u;
                        const std::uint32_t vertices = menu_car_u32(descriptor + 0x3cu);
                        const std::uint32_t triangles = menu_car_u32(descriptor + 0x40u);
                        const std::uint32_t indices = menu_car_u32(descriptor + 0x5cu);
                        if (vertices == 0u || triangles == 0u || indices != triangles * 3u ||
                            descriptor_count >= kMaxWorldDescriptors) {
                            continue;
                        }
                        CarDescriptor& output = descriptors[descriptor_count++];
                        output.vertex_count = vertices;
                        output.triangle_count = triangles;
                        output.index_offset = menu_car_u32(descriptor + 0x44u);
                        output.index_count = indices;
                        output.render_flags = menu_car_u32(descriptor + 0x38u);
                        output.material_index = menu_car_u32(descriptor + 0x30u);
                        output.stream_index = menu_car_u32(descriptor + 0x34u);
                        output.vertex_offset = menu_car_u32(descriptor + 0x48u);
                    }
                }
            } else if (tag == kWorldIndexBufferTag && chunk_size > 0u) {
                std::size_t prefix = world_padding_11_length(menu_car_geometry + chunk_payload, chunk_size);
                if (chunk_size >= prefix && (chunk_size - prefix) % 2u == 0u) {
                    index_base = chunk_payload + prefix;
                    index_bytes = chunk_size - prefix;
                }
            } else if (tag == kWorldExtraVertexBufferTag && chunk_size > 0u) {
                const std::size_t prefix = world_padding_11_length(menu_car_geometry + chunk_payload, chunk_size);
                if (chunk_size >= prefix && stream_count < kMaxWorldVertexStreams) {
                    WorldVertexStream& stream = streams[stream_count++];
                    stream.offset = chunk_payload + prefix;
                    stream.byte_count = chunk_size - prefix;
                }
            } else if (tag == kWorldMaterialTag && material_count < kMaxWorldDescriptors) {
                (void)copy_world_material_name(menu_car_geometry + chunk_payload, chunk_size,
                                               materials[material_count], sizeof(materials[material_count]));
                if (materials[material_count][0] != '\0') {
                    ++material_count;
                }
            }
            chunk = chunk_payload + chunk_size;
        }

        if (descriptor_count == 0u || index_bytes == 0u || stream_count == 0u) {
            return;
        }

        std::uint64_t total_vertices = 0u;
        for (unsigned i = 0u; i < descriptor_count; ++i) {
            total_vertices += descriptors[i].vertex_count;
        }
        if (total_vertices == 0u || total_vertices > 0xffffffffu) {
            return;
        }

        // Rescate del stream correcto: filtramos el array para hallar el que coincida con el total de vÃ©rtices
        WorldVertexStream* valid_stream = nullptr;
        std::size_t stride = 0u;
        for (unsigned s = 0u; s < stream_count; ++s) {
            // World streams use all four layouts documented by the original
            // parser. The installed STREAML2RA data includes 60-byte records;
            // omitting that stride silently drops otherwise valid scenery.
            for (const std::size_t candidate :
                 {24u, 36u, 32u, 40u, 44u, 48u, 60u, 64u}) {
                if (streams[s].byte_count % candidate == 0u &&
                    streams[s].byte_count / candidate == total_vertices &&
                    menu_car_vertex_stream_plausible(streams[s].offset, streams[s].byte_count, candidate)) {
                    stride = candidate;
                    valid_stream = &streams[s];
                    break;
                }
            }
            if (valid_stream != nullptr) break;
        }

        if (valid_stream == nullptr || stride == 0u) {
            return;
        }

        const std::size_t index_count = index_bytes / 2u;
        std::uint32_t maximum_index = 0u;
        for (std::size_t i = 0u; i < index_count; ++i) {
            const std::size_t at = index_base + i * 2u;
            const std::uint32_t value = menu_car_geometry[at] |
                (static_cast<std::uint32_t>(menu_car_geometry[at + 1u]) << 8u);
            maximum_index = value > maximum_index ? value : maximum_index;
        }
        if (maximum_index >= total_vertices) {
            return;
        }

        for (unsigned i = 0u; i < descriptor_count; ++i) {
            const CarDescriptor& descriptor = descriptors[i];
            const std::size_t begin = static_cast<std::size_t>(descriptor.index_offset) * 2u;
            const std::size_t bytes = static_cast<std::size_t>(descriptor.index_count) * 2u;
            if (begin > index_bytes || bytes > index_bytes - begin) {
                continue;
            }
            MenuCarMesh mesh;
            mesh.vertex_offset = static_cast<std::uint32_t>(valid_stream->offset);
            mesh.vertex_count = static_cast<std::uint32_t>(total_vertices);
            mesh.vertex_stride = static_cast<std::uint32_t>(stride);
            mesh.index_offset = static_cast<std::uint32_t>(index_base + begin);
            mesh.index_count = descriptor.index_count;
            const unsigned material_index = descriptor.material_index < material_count
                ? descriptor.material_index : i;
            if (material_index < material_count) {
                std::memcpy(mesh.material_name, materials[material_index], sizeof(mesh.material_name));
            }
            add_menu_car_mesh(menu_car_scene, mesh);
        }
    };

    for (std::size_t offset = 0u;
         offset + 8u <= menu_car_scene.geometry_size;) {
        const std::uint32_t id = menu_car_u32(offset);
        const std::uint32_t size = menu_car_u32(offset + 4u);
        if (id == kWorldGeometryTag &&
            size <= menu_car_scene.geometry_size - offset - 8u) {
            parse_car_geometry(offset + 8u, size);
            offset += 8u + size;
        } else {
            ++offset;
        }
    }
    menu_car_scene.loaded = menu_car_scene.mesh_count != 0;
    return menu_car_scene.loaded;
}

}
