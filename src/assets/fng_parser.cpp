#include "asset_store_internal.hpp"
namespace nfsmw::assets {

bool AssetStore::field_at(const std::uint8_t* data, std::size_t begin,
              std::size_t end, std::size_t offset, const char* tag,
              std::uint16_t& field_size) {
    if (!bytes_match(data, end, offset, tag) || offset < begin ||
        offset + 4 > end) {
        return false;
    }
    field_size = read_u16_le(data + offset + 2);
    return field_size <= end - (offset + 4);
}

bool AssetStore::inside_sad(const std::uint8_t* data, std::size_t begin,
                std::size_t offset) {
    const std::size_t first = offset > kFngSadBytes
        ? offset - kFngSadBytes
        : begin;
    for (std::size_t candidate = first; candidate <= offset; ++candidate) {
        if (candidate >= begin && bytes_match(data, offset + 1, candidate,
                                              "SAD") &&
            offset < candidate + kFngSadBytes) {
            return true;
        }
    }
    return false;
}

void AssetStore::parse_fng_object(const std::uint8_t* data, std::size_t payload,
                      std::size_t end, nfsmw::assets::FngObject& object) {
    for (std::size_t offset = payload; offset + 4 <= end; ++offset) {
        if (inside_sad(data, payload, offset)) {
            continue;
        }
        std::uint16_t size = 0;
        if (field_at(data, payload, end, offset, "Ot", size) && size >= 4) {
            object.type = read_u32_le(data + offset + 4);
        } else if (field_at(data, payload, end, offset, "Oh", size) &&
                   size >= 4) {
            object.object_hash = read_u32_le(data + offset + 4);
        } else if (field_at(data, payload, end, offset, "OP", size) &&
                   size >= 4) {
            object.node_id = read_u32_le(data + offset + 4);
            if (size >= 16) {
                object.resource_index = read_u32_le(data + offset + 4 + 12);
            }
        } else if (field_at(data, payload, end, offset, "PA", size) &&
                   size >= 4) {
            object.parent_id = read_u32_le(data + offset + 4);
        } else if (field_at(data, payload, end, offset, "If", size) &&
                   size >= 4) {
            object.if_value = read_u32_le(data + offset + 4);
            object.has_if = true;
            // This is a visibility/appearance candidate only. In MW the
            // complete meaning is selected by the active Scrp/FI state;
            // retaining the raw If value avoids hiding objects prematurely.
            object.visible_candidate = object.if_value != 0;
        } else if (field_at(data, payload, end, offset, "Sb", size) &&
                   size >= 4) {
            // Preserve the raw selector. The extracted FNG shows small Sb
            // values, so interpreting it as a localization hash here would
            // silently bind labels to the wrong Spanish.bin entries.
            object.sb_value = read_u32_le(data + offset + 4);
            object.has_sb = true;
        } else if (field_at(data, payload, end, offset, "St", size)) {
            object.has_text = read_utf16_text(
                data + offset + 4, size, object.text, sizeof(object.text));
        }
    }

    for (std::size_t offset = payload; offset + kFngSadBytes <= end; ++offset) {
        if (!bytes_match(data, end, offset, "SAD")) {
            continue;
        }
        object.x = read_f32_le(data + offset + 0x20);
        object.y = read_f32_le(data + offset + 0x24);
        object.width = read_f32_le(data + offset + 0x28);
        object.height = read_f32_le(data + offset + 0x2c);
        object.scale_x = read_f32_le(data + offset + 0x3c);
        object.scale_y = read_f32_le(data + offset + 0x40);
        if (!finite_layout_value(object.scale_x) || object.scale_x <= 0.0f) {
            object.scale_x = 1.0f;
        }
        if (!finite_layout_value(object.scale_y) || object.scale_y <= 0.0f) {
            object.scale_y = 1.0f;
        }
        object.has_rect = true;
        break;
    }
    if (object.node_id == 0) {
        object.node_id = object.fob_hash;
    }
}

bool AssetStore::finite_layout_value(float value) {
    return std::isfinite(value) && std::fabs(value) < 8192.0f;
}

bool AssetStore::read_fng_field_u32(const std::uint8_t* data, std::size_t begin,
                        std::size_t end, const char* tag,
                        std::uint32_t& value) {
    for (std::size_t offset = begin; offset + 8 <= end; ++offset) {
        std::uint16_t field_size = 0;
        if (!field_at(data, begin, end, offset, tag, field_size) ||
            field_size < 4) {
            continue;
        }
        value = read_u32_le(data + offset + 4);
        return true;
    }
    return false;
}

bool AssetStore::read_fng_field(const std::uint8_t* data, std::size_t begin,
                    std::size_t end, const char* tag,
                    const std::uint8_t*& payload, std::uint16_t& size) {
    for (std::size_t offset = begin; offset + 8 <= end; ++offset) {
        if (!field_at(data, begin, end, offset, tag, size)) {
            continue;
        }
        payload = data + offset + 4;
        return true;
    }
    return false;
}

void AssetStore::parse_kd_rect_candidate(const std::uint8_t* bytes, std::size_t size,
                             nfsmw::assets::FngStateRecord& state) {
    if (bytes == nullptr || size < 16) {
        return;
    }
    // Kd is an opcode payload, not a plain rectangle record. Search aligned
    // float quads and keep only plausible logical-canvas dimensions. The raw
    // Scrp/FI fields remain authoritative until the opcode table is complete.
    for (std::size_t offset = 0; offset + 16 <= size; offset += 4) {
        const float x = read_f32_le(bytes + offset + 0);
        const float y = read_f32_le(bytes + offset + 4);
        const float width = read_f32_le(bytes + offset + 8);
        const float height = read_f32_le(bytes + offset + 12);
        if (!finite_layout_value(x) || !finite_layout_value(y) ||
            !finite_layout_value(width) || !finite_layout_value(height) ||
            width <= 0.5f || height <= 0.5f || width > 4096.0f ||
            height > 4096.0f) {
            continue;
        }
        state.x = x;
        state.y = y;
        state.width = width;
        state.height = height;
        state.has_rect_candidate = true;
        return;
    }
}

void AssetStore::parse_fng_fi_words(const std::uint8_t* data, std::size_t begin,
                        std::size_t end, nfsmw::assets::FngStateRecord& state) {
    // FI is a typed opcode payload. Older code only kept its first two words,
    // which lost the remaining arguments used by profile/menu state changes.
    // Preserve every aligned u32 in the bounded record; the first word is the
    // raw visibility/operation mask and the second is its argument.
    for (std::size_t offset = begin; offset + 8 <= end; ++offset) {
        std::uint16_t field_size = 0;
        if (!field_at(data, begin, end, offset, "FI", field_size) ||
            field_size < 4 || (field_size % 4u) != 0) {
            continue;
        }
        const std::size_t remaining_words =
            nfsmw::assets::kMaxFngFiWords - state.fi_word_count;
        const std::size_t word_count = std::min<std::size_t>(
            field_size / 4u, remaining_words);
        for (std::size_t word = 0; word < word_count; ++word) {
            state.fi_words[state.fi_word_count++] =
                read_u32_le(data + offset + 4u + word * 4u);
        }
        if (state.fi_word_count != 0) {
            state.flags = state.fi_words[0];
            state.flag_argument = state.fi_word_count > 1
                ? state.fi_words[1] : 0;
            state.has_flags = true;
            state.visibility_candidate =
                (state.flags & 0x80000000u) == 0;
        }
        offset += 4u + field_size - 1u;
    }
}

void AssetStore::parse_fng_states(const std::uint8_t* data, std::size_t begin,
                      std::size_t end, nfsmw::assets::FngUiSummary& result) {
    for (std::size_t offset = begin; offset + 8 <= end; ++offset) {
        if (!bytes_match(data, end, offset, "Scrp")) {
            continue;
        }
        const std::uint32_t record_size = read_u32_le(data + offset + 4);
        const std::size_t payload = offset + 8;
        if (record_size == 0 || record_size > end - payload) {
            continue;
        }
        if (result.state_count < nfsmw::assets::kMaxFngStates) {
            nfsmw::assets::FngStateRecord& state =
                result.states[result.state_count++];
            state.source_offset = static_cast<std::uint32_t>(offset);
            state.record_size = record_size;
            const std::uint8_t* sh_payload = nullptr;
            std::uint16_t sh_size = 0;
            if (read_fng_field(data, payload, payload + record_size, "Sh",
                               sh_payload, sh_size) && sh_size >= 4) {
                state.target_hash = read_u32_le(sh_payload);
                state.has_target = true;
                if (sh_size >= 16) {
                    state.variant = read_u32_le(sh_payload + sh_size - 4);
                }
            }

            parse_fng_fi_words(data, payload, payload + record_size, state);

            state.has_transition = read_fng_field_u32(
                data, payload, payload + record_size, "To", state.transition);
            const std::uint8_t* kd_payload = nullptr;
            std::uint16_t kd_size = 0;
            if (read_fng_field(data, payload, payload + record_size, "Kd",
                               kd_payload, kd_size)) {
                parse_kd_rect_candidate(kd_payload, kd_size, state);
            }
        }
        offset = payload + record_size - 1;
    }
}

std::uint32_t AssetStore::find_fng_object(const nfsmw::assets::FngUiSummary& result,
                              std::uint32_t id) {
    for (std::size_t i = 0; i < result.object_count; ++i) {
        const nfsmw::assets::FngObject& object = result.objects[i];
        if (object.object_hash == id || object.fob_hash == id ||
            object.node_id == id) {
            return static_cast<std::uint32_t>(i);
        }
    }
    return 0xffffffffu;
}

std::uint32_t AssetStore::find_parent_object(const nfsmw::assets::FngUiSummary& result,
                                 std::uint32_t parent_id) {
    if (parent_id == 0) {
        return 0xffffffffu;
    }
    return find_fng_object(result, parent_id);
}

void AssetStore::resolve_fng_layout(nfsmw::assets::FngUiSummary& result) {
    result.visible_object_count = 0;
    result.hidden_object_count = 0;
    result.layout_bounds_valid = false;
    result.layout_min_x = 0.0f;
    result.layout_min_y = 0.0f;
    result.layout_max_x = 0.0f;
    result.layout_max_y = 0.0f;

    for (std::size_t i = 0; i < result.object_count; ++i) {
        nfsmw::assets::FngObject& object = result.objects[i];
        const bool own_position = object.has_rect &&
            finite_layout_value(object.x) && finite_layout_value(object.y);
        if (!own_position && object.parent_id == 0) {
            continue;
        }
        // Image children in FrontB commonly carry their transform on the
        // parent container and have no SAD record of their own. Start at the
        // child origin and accumulate the parent chain instead of dropping
        // those original resources from the layout.
        object.world_x = own_position ? object.x : 0.0f;
        object.world_y = own_position ? object.y : 0.0f;
        object.world_width = object.has_rect && finite_layout_value(object.width)
            ? object.width : 0.0f;
        object.world_height = object.has_rect && finite_layout_value(object.height)
            ? object.height : 0.0f;
        bool visited[nfsmw::assets::kMaxFngObjects]{};
        std::uint32_t parent_id = object.parent_id;
        for (std::size_t depth = 0; depth < nfsmw::assets::kMaxFngObjects;
             ++depth) {
            const std::uint32_t parent = find_parent_object(result, parent_id);
            if (parent == 0xffffffffu || parent >= result.object_count ||
                visited[parent]) {
                break;
            }
            visited[parent] = true;
            const nfsmw::assets::FngObject& parent_object = result.objects[parent];
            if (parent_object.has_rect &&
                finite_layout_value(parent_object.x) &&
                finite_layout_value(parent_object.y)) {
                object.world_x += parent_object.x;
                object.world_y += parent_object.y;
                object.scale_x *= parent_object.scale_x;
                object.scale_y *= parent_object.scale_y;
            }
            parent_id = parent_object.parent_id;
        }
        // Width/height are not populated for every MW FEng object (labels
        // commonly carry their dimensions in the font/resource). Position
        // and rect validity are therefore reported separately.
        object.has_world_position = true;
        // Most Wanted FEng uses a centered logical origin. Convert the
        // accumulated transform to the 640x480 logical canvas; the Vita
        // renderer will apply its final scale/letterbox transform later.
        object.canvas_x = object.world_x + 320.0f;
        object.canvas_y = object.world_y + 240.0f;
        object.has_world_rect = object.world_width > 0.0f &&
                                object.world_height > 0.0f;

        const float right = object.canvas_x + object.world_width;
        const float bottom = object.canvas_y + object.world_height;
        if (!result.layout_bounds_valid) {
            result.layout_min_x = object.canvas_x;
            result.layout_min_y = object.canvas_y;
            result.layout_max_x = right;
            result.layout_max_y = bottom;
            result.layout_bounds_valid = true;
        } else {
            result.layout_min_x = std::min(result.layout_min_x,
                                           object.canvas_x);
            result.layout_min_y = std::min(result.layout_min_y,
                                           object.canvas_y);
            result.layout_max_x = std::max(result.layout_max_x, right);
            result.layout_max_y = std::max(result.layout_max_y, bottom);
        }
    }
    for (std::size_t i = 0; i < result.state_count; ++i) {
        nfsmw::assets::FngStateRecord& state = result.states[i];
        if (state.has_target) {
            state.object_index = find_fng_object(result, state.target_hash);
        }
    }

    // A FEng object may be controlled by several Scrp records. Keep the
    // aggregate as diagnostic data: it tells the renderer whether an object
    // has a state-controlled visibility candidate without pretending that we
    // have already decoded the complete FI opcode state machine.
    for (std::size_t i = 0; i < result.object_count; ++i) {
        nfsmw::assets::FngObject& object = result.objects[i];
        bool has_state = false;
        bool any_visible = false;
        for (std::size_t state_index = 0;
             state_index < result.state_count; ++state_index) {
            const nfsmw::assets::FngStateRecord& state =
                result.states[state_index];
            if (state.object_index != i || !state.has_flags) {
                continue;
            }
            has_state = true;
            any_visible = any_visible || state.visibility_candidate;
        }
        object.has_state_visibility = has_state;
        object.state_visibility_candidate = any_visible;
        const bool visible = has_state ? any_visible : object.visible_candidate;
        if (visible) {
            ++result.visible_object_count;
        } else {
            ++result.hidden_object_count;
        }
    }
}

void AssetStore::parse_fng_receiver_routes(const std::uint8_t* data, std::size_t size,
                               nfsmw::assets::FngUiSummary& result) {
    for (std::size_t offset = 0; offset + 8 <= size; ++offset) {
        if (!bytes_match(data, size, offset, "MsgR")) {
            continue;
        }
        const std::uint32_t record_size = read_u32_le(data + offset + 4);
        const std::size_t payload = offset + 8;
        if (record_size > size - payload) {
            continue;
        }
        ++result.message_record_count;
        const std::size_t end = payload + record_size;
        std::uint32_t message_hash = 0;
        std::uint32_t receiver_index = 0;
        std::uint32_t receiver_hash = 0;
        bool have_message = false;
        bool have_receiver_index = false;
        bool have_receiver_hash = false;
        for (std::size_t cursor = payload; cursor + 4 <= end;) {
            const char* field_tag = nullptr;
            if (bytes_match(data, end, cursor, "Mi")) {
                field_tag = "Mi";
            } else if (bytes_match(data, end, cursor, "Ri")) {
                field_tag = "Ri";
            } else if (bytes_match(data, end, cursor, "Ru")) {
                field_tag = "Ru";
            } else if (bytes_match(data, end, cursor, "Rt")) {
                field_tag = "Rt";
            }
            if (field_tag == nullptr) {
                ++cursor;
                continue;
            }
            const std::uint16_t field_size = read_u16_le(data + cursor + 2);
            if (field_size > end - (cursor + 4)) {
                ++cursor;
                continue;
            }
            if (field_size >= 4) {
                const std::uint32_t value = read_u32_le(data + cursor + 4);
                if (field_tag[0] == 'M') {
                    message_hash = value;
                    have_message = true;
                } else if (field_tag[1] == 'i') {
                    receiver_index = value;
                    have_receiver_index = true;
                } else if (field_tag[1] == 'u') {
                    receiver_hash = value;
                    have_receiver_hash = true;
                } else if (have_receiver_index && have_receiver_hash &&
                           have_message &&
                           result.receiver_route_count <
                               nfsmw::assets::kMaxFngReceiverRoutes) {
                    nfsmw::assets::FngReceiverRoute& route =
                        result.receiver_routes[result.receiver_route_count++];
                    route.message_hash = message_hash;
                    route.receiver_index = receiver_index;
                    route.receiver_hash = receiver_hash;
                    route.receiver_type = value;
                    have_receiver_index = false;
                    have_receiver_hash = false;
                }
            }
            cursor += 4u + field_size;
        }
        offset = end - 1u;
    }
}

bool AssetStore::parse_fng(const std::uint8_t* data, std::size_t size,
               nfsmw::assets::FngUiSummary& result) {
    if (data == nullptr || size < 8 || !bytes_match(data, size, 0, "FEn")) {
        return false;
    }
    result.fng_bytes = static_cast<std::uint32_t>(size);
    for (std::size_t section = 0; section + 8 <= size; ++section) {
        if (!bytes_match(data, size, section, "Obj") ||
            data[section + 3] != 0xccu) {
            continue;
        }
        const std::uint32_t section_size = read_u32_le(data + section + 4);
        const std::size_t payload = section + 8;
        if (section_size > size - payload) {
            continue;
        }
        const std::size_t section_end = payload + section_size;
        for (std::size_t offset = payload; offset + 16 <= section_end;
             ++offset) {
            if (!bytes_match(data, section_end, offset, "FOb") ||
                !bytes_match(data, section_end, offset + 8, "ObjD")) {
                continue;
            }
            const std::uint32_t object_size = read_u32_le(data + offset + 12);
            const std::size_t object_payload = offset + 16;
            if (object_size > section_end - object_payload) {
                continue;
            }
            if (result.object_count < nfsmw::assets::kMaxFngObjects) {
                nfsmw::assets::FngObject& object =
                    result.objects[result.object_count++];
                object.source_offset = static_cast<std::uint32_t>(offset);
                object.fob_hash = read_u32_le(data + offset + 3);
                parse_fng_object(data, object_payload,
                                 object_payload + object_size, object);
                if (object.type == 2u && object.has_text) {
                    ++result.label_count;
                }
                if (object.type == 1u) {
                    ++result.image_count;
                }
            }
            offset = object_payload + object_size - 1;
        }
        result.main_menu_found = result.object_count > 0;
        parse_fng_states(data, payload, section_end, result);
        resolve_fng_layout(result);
        parse_fng_receiver_routes(data, size, result);
        return result.main_menu_found;
    }
    return false;
}

}
