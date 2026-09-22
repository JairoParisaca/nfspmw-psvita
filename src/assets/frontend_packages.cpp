#include "asset_store_internal.hpp"
namespace nfsmw::assets {

bool AssetStore::load_frontend_package() {
    if (frontend_loaded) {
        return frontend_expanded_size != 0u;
    }
    frontend_expanded_size = 0u;

    char frontend_path[128]{};
    if (!resolve_data_path("FRONTEND/FrontB.lzc", frontend_path,
                           sizeof(frontend_path))) {
        return false;
    }
    const nfsmw::platform::FileHandle file =
        nfsmw::platform::open_file(frontend_path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    const std::int64_t file_end =
        nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekEnd);
    if (file_end < 16) {
        nfsmw::platform::close_file(file);
        return false;
    }
    const std::uint64_t file_size = static_cast<std::uint64_t>(file_end);

    const auto load_member = [&](std::uint64_t offset,
                                 std::uint32_t compressed_size) {
        if (compressed_size < 16u ||
            compressed_size > kFrontendCompressedCapacity ||
            offset > file_size ||
            static_cast<std::uint64_t>(compressed_size) > file_size - offset ||
            frontend_expanded_size >= kFrontendExpandedCapacity) {
            return false;
        }
        if (!read_exact_at(file, offset, frontend_compressed,
                           compressed_size)) {
            return false;
        }
        std::size_t output_size = 0u;
        if (!decompress_jdlz_buffer(
                frontend_compressed, compressed_size,
                frontend_expanded + frontend_expanded_size,
                kFrontendExpandedCapacity - frontend_expanded_size,
                output_size)) {
            return false;
        }
        frontend_expanded_size += output_size;
        return output_size != 0u;
    };

    std::uint8_t header[16]{};
    if (!read_exact_at(file, 0u, header, sizeof(header))) {
        nfsmw::platform::close_file(file);
        return false;
    }
    if (std::memcmp(header, "JDLZ", 4u) == 0 && header[4] == 0x02u &&
        header[5] == 0x10u) {
        const std::uint32_t compressed_size = read_u32_le(header + 12u);
        const bool loaded = load_member(0u, compressed_size);
        nfsmw::platform::close_file(file);
        frontend_loaded = loaded;
        if (!loaded) {
            frontend_expanded_size = 0u;
        }
        return loaded;
    }

    // The current PC installation uses a raw chunk container. Scan in
    // bounded windows, preserving the overlap needed for a 16-byte JDLZ
    // header, then decode each member directly into the package buffer.
    std::uint64_t offset = 0u;
    std::size_t carry = 0u;
    std::uint64_t last_member = 0u;
    bool have_last_member = false;
    unsigned member_count = 0u;
    while (offset < file_size) {
        const std::size_t requested = static_cast<std::size_t>(std::min<
            std::uint64_t>(kFrontendScanWindow, file_size - offset));
        if (!read_exact_at(file, offset, frontend_scan + carry, requested)) {
            nfsmw::platform::close_file(file);
            frontend_expanded_size = 0u;
            return false;
        }
        const std::size_t available = carry + requested;
        const std::uint64_t base = offset - carry;
        for (std::size_t i = 0u; i + 16u <= available; ++i) {
            const std::uint64_t member_offset = base + i;
            if (have_last_member && member_offset <= last_member) {
                continue;
            }
            const std::uint8_t* candidate = frontend_scan + i;
            if (std::memcmp(candidate, "JDLZ", 4u) != 0 ||
                candidate[4] != 0x02u || candidate[5] != 0x10u) {
                continue;
            }
            const std::uint32_t compressed_size =
                read_u32_le(candidate + 12u);
            if (compressed_size < 16u ||
                static_cast<std::uint64_t>(compressed_size) >
                    file_size - member_offset) {
                continue;
            }
            if (!load_member(member_offset, compressed_size)) {
                nfsmw::platform::close_file(file);
                frontend_expanded_size = 0u;
                return false;
            }
            last_member = member_offset;
            have_last_member = true;
            ++member_count;
        }

        const std::size_t next_carry = std::min<std::size_t>(15u, available);
        if (next_carry != 0u) {
            std::memmove(frontend_scan,
                         frontend_scan + available - next_carry,
                         next_carry);
        }
        carry = next_carry;
        offset += requested;
    }
    nfsmw::platform::close_file(file);
    frontend_loaded = member_count != 0u && frontend_expanded_size != 0u;
    if (!frontend_loaded) {
        frontend_expanded_size = 0u;
    }
    return frontend_loaded;
}

bool AssetStore::read_frontend_fng_file(const char* path, const char* fng_name,
                            FngUiSummary& result) {
    if (path == nullptr || fng_name == nullptr) {
        return false;
    }
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    const std::int64_t file_end = nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekEnd);
    if (file_end <= 0 ||
        static_cast<std::uint64_t>(file_end) > kFrontendFngCapacity) {
        nfsmw::platform::close_file(file);
        return false;
    }
    const std::size_t fng_size = static_cast<std::size_t>(file_end);
    FngUiSummary parsed;
    if (!read_exact_at(file, 0, frontend_fng, fng_size) ||
        !parse_fng(frontend_fng, fng_size, parsed)) {
        nfsmw::platform::close_file(file);
        return false;
    }
    nfsmw::platform::close_file(file);
    parsed.read_ok = true;
    parsed.decompressed_bytes = static_cast<std::uint32_t>(fng_size);
    std::strncpy(parsed.fng_name, fng_name,
                 sizeof(parsed.fng_name) - 1);
    parsed.fng_name[sizeof(parsed.fng_name) - 1] = '\0';
    result = parsed;
    return true;
}

FngUiSummary AssetStore::read_frontend_fng(const char* fng_name) {
    FngUiSummary result;
    if (fng_name == nullptr || fng_name[0] == '\0') {
        return result;
    }

    // The host extraction keeps the original FEn bytes intact and is much
    // cheaper at runtime than inflating the 6.7 MiB FrontB package once per
    // screen. Packaging places those files under FRONTEND/fng/; FrontB.lzc
    // remains the fallback for installations that only contain the original
    // game files.
    char extracted_relative[128]{};
    const int extracted_length = std::snprintf(
        extracted_relative, sizeof(extracted_relative), "FRONTEND/fng/%s",
        fng_name);
    if (extracted_length > 0 &&
        static_cast<std::size_t>(extracted_length) <
            sizeof(extracted_relative)) {
        char extracted_path[160]{};
        if (resolve_data_path(extracted_relative, extracted_path,
                              sizeof(extracted_path)) &&
            read_frontend_fng_file(extracted_path, fng_name, result)) {
            std::printf("[nfsmw-fng-source] %s <- extracted FRONTEND/fng/%s\n",
                        fng_name, fng_name);
            return result;
        }
    }

    if (!frontend_loaded && !load_frontend_package()) {
        return result;
    }
    const std::size_t expanded_size = frontend_expanded_size;
    result.decompressed_bytes = static_cast<std::uint32_t>(expanded_size);
    result.outer_decompressed = true;

    // Newer PC releases store each FEng screen as a separate JDLZ member.
    // load_frontend_package() concatenates the validated members, so parse a
    // direct FEn root before trying the legacy nested-JDLZ layout.
    for (std::size_t offset = 0u; offset + 8u <= expanded_size; ++offset) {
        if (!bytes_match(frontend_expanded, expanded_size, offset, "FEn") ||
            !contains_bytes(frontend_expanded + offset,
                            expanded_size - offset, fng_name)) {
            continue;
        }
        FngUiSummary parsed;
        if (parse_fng(frontend_expanded + offset, expanded_size - offset,
                      parsed)) {
            parsed.read_ok = true;
            std::strncpy(parsed.fng_name, fng_name,
                         sizeof(parsed.fng_name) - 1);
            parsed.fng_name[sizeof(parsed.fng_name) - 1] = '\0';
            result = parsed;
            result.compressed_bytes = 0u;
            result.decompressed_bytes = static_cast<std::uint32_t>(expanded_size);
            result.outer_decompressed = true;
            std::printf("[nfsmw-fng] %s source=chunked objects=%u states=%u routes=%u\n",
                        result.fng_name,
                        static_cast<unsigned>(result.object_count),
                        static_cast<unsigned>(result.state_count),
                        static_cast<unsigned>(result.receiver_route_count));
            return result;
        }
    }

    for (std::size_t offset = 0; offset + 16 <= expanded_size; ++offset) {
        if (!bytes_match(frontend_expanded, expanded_size, offset, "JDLZ")) {
            continue;
        }
        const std::uint32_t nested_output_size =
            read_u32_le(frontend_expanded + offset + 8);
        const std::uint32_t nested_input_size =
            read_u32_le(frontend_expanded + offset + 12);
        if (nested_input_size < 16 ||
            nested_input_size > expanded_size - offset ||
            nested_output_size > kFrontendFngCapacity) {
            continue;
        }

        std::size_t fng_size = 0;
        if (!decompress_jdlz_buffer(
                frontend_expanded + offset, nested_input_size, frontend_fng,
                kFrontendFngCapacity, fng_size)) {
            continue;
        }
        if (!bytes_match(frontend_fng, fng_size, 0, "FEn") ||
            !contains_bytes(frontend_fng, fng_size, fng_name)) {
            continue;
        }

        if (parse_fng(frontend_fng, fng_size, result)) {
            result.read_ok = true;
            std::strncpy(result.fng_name, fng_name,
                         sizeof(result.fng_name) - 1);
            result.fng_name[sizeof(result.fng_name) - 1] = '\0';
            std::printf("[nfsmw-fng] %s objects=%u states=%u routes=%u\n",
                        result.fng_name,
                        static_cast<unsigned>(result.object_count),
                        static_cast<unsigned>(result.state_count),
                        static_cast<unsigned>(result.receiver_route_count));
            std::printf(
                "[nfsmw-layout] %s visible=%u hidden=%u bounds=%u "
                "canvas=(%0.1f,%0.1f)-(%0.1f,%0.1f)\n",
                result.fng_name,
                static_cast<unsigned>(result.visible_object_count),
                static_cast<unsigned>(result.hidden_object_count),
                result.layout_bounds_valid ? 1u : 0u,
                result.layout_min_x, result.layout_min_y,
                result.layout_max_x, result.layout_max_y);
            const std::size_t state_log_count =
                std::min<std::size_t>(result.state_count, 12);
            for (std::size_t i = 0; i < state_log_count; ++i) {
                const FngStateRecord& state = result.states[i];
                std::printf(
                    "[nfsmw-fng] state[%u] target=0x%08x variant=%u "
                    "flags=0x%08x fi_words=%u visible=%u object=%u rect=%u "
                    "world=%0.1f,%0.1f\n",
                    static_cast<unsigned>(i),
                    static_cast<unsigned>(state.target_hash),
                    static_cast<unsigned>(state.variant),
                    static_cast<unsigned>(state.flags),
                    static_cast<unsigned>(state.fi_word_count),
                    state.visibility_candidate ? 1u : 0u,
                    static_cast<unsigned>(state.object_index),
                    state.has_rect_candidate ? 1u : 0u,
                    state.x, state.y);
            }
            const std::size_t object_log_count =
                std::min<std::size_t>(result.object_count, 48);
            for (std::size_t i = 0; i < object_log_count; ++i) {
                const FngObject& object = result.objects[i];
                if (!object.has_world_position && !object.has_text) {
                    continue;
                }
                std::printf(
                    "[nfsmw-layout] object[%u] off=0x%08x type=%u "
                    "parent=0x%08x if=%u state=%u visible=%u "
                    "local=%0.1f,%0.1f,%0.1f,%0.1f "
                    "canvas=%0.1f,%0.1f text=\"%s\"\n",
                    static_cast<unsigned>(i),
                    static_cast<unsigned>(object.source_offset),
                    static_cast<unsigned>(object.type),
                    static_cast<unsigned>(object.parent_id),
                    object.has_if ? 1u : 0u,
                    object.has_state_visibility ? 1u : 0u,
                    (object.has_state_visibility
                         ? object.state_visibility_candidate
                         : object.visible_candidate)
                        ? 1u
                        : 0u,
                    object.x, object.y, object.width, object.height,
                    object.canvas_x, object.canvas_y,
                    object.has_text ? object.text : "");
            }
            return result;
        }
    }
    return result;
}

bool AssetStore::write_frontend_layout_map(const FngUiSummary* const* summaries,
                               std::size_t summary_count,
                               const char* output_path) {
    if (summaries == nullptr || summary_count == 0 || output_path == nullptr ||
        output_path[0] == '\0') {
        return false;
    }
    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(output_path,
                                  nfsmw::platform::WriteOnly | nfsmw::platform::Create | nfsmw::platform::Truncate,
                                  0666);
    if (file < 0) {
        return false;
    }

    bool write_ok = true;
    auto write_line = [&](const char* format, auto... arguments) {
        if (!write_ok) {
            return;
        }
        char line[512]{};
        const int length = std::snprintf(line, sizeof(line), format,
                                         arguments...);
        if (length <= 0 || static_cast<std::size_t>(length) >= sizeof(line) ||
            nfsmw::platform::write_file(file, line, static_cast<std::size_t>(length)) != length) {
            write_ok = false;
        }
    };

    write_line("NFSMW FEng layout map\n");
    write_line("canvas=640x480\n");
    for (std::size_t summary_index = 0; summary_index < summary_count;
         ++summary_index) {
        if (summaries[summary_index] == nullptr) {
            continue;
        }
        const FngUiSummary& summary = *summaries[summary_index];
        write_line("\n[fng] name=%s read_ok=%u objects=%u states=%u "
                   "visible=%u hidden=%u bounds_valid=%u "
                   "bounds=%0.1f,%0.1f,%0.1f,%0.1f\n",
                   summary.fng_name, summary.read_ok ? 1u : 0u,
                   static_cast<unsigned>(summary.object_count),
                   static_cast<unsigned>(summary.state_count),
                   static_cast<unsigned>(summary.visible_object_count),
                   static_cast<unsigned>(summary.hidden_object_count),
                   summary.layout_bounds_valid ? 1u : 0u,
                   summary.layout_min_x, summary.layout_min_y,
                   summary.layout_max_x, summary.layout_max_y);
        for (std::size_t object_index = 0;
             object_index < summary.object_count; ++object_index) {
            const FngObject& object = summary.objects[object_index];
            if (!object.has_world_position && !object.has_text) {
                continue;
            }
            write_line(
                "object=%u offset=0x%08x fob=0x%08x oh=0x%08x "
                "node=0x%08x parent=0x%08x type=%u if=%u state=%u "
                "visible=%u local=%0.1f,%0.1f,%0.1f,%0.1f "
                "canvas=%0.1f,%0.1f text=\"%s\"\n",
                static_cast<unsigned>(object_index),
                static_cast<unsigned>(object.source_offset),
                static_cast<unsigned>(object.fob_hash),
                static_cast<unsigned>(object.object_hash),
                static_cast<unsigned>(object.node_id),
                static_cast<unsigned>(object.parent_id),
                static_cast<unsigned>(object.type), object.has_if ? 1u : 0u,
                object.has_state_visibility ? 1u : 0u,
                (object.has_state_visibility
                     ? object.state_visibility_candidate
                     : object.visible_candidate)
                    ? 1u
                    : 0u,
                object.x, object.y, object.width, object.height,
                object.canvas_x, object.canvas_y,
                object.has_text ? object.text : "");
        }
        for (std::size_t state_index = 0;
             state_index < summary.state_count; ++state_index) {
            const FngStateRecord& state = summary.states[state_index];
            write_line(
                "state=%u offset=0x%08x size=0x%08x target=0x%08x "
                "object=%u flags=0x%08x flag_arg=0x%08x visible=%u "
                "transition=0x%08x rect=%u %0.1f,%0.1f,%0.1f,%0.1f\n",
                static_cast<unsigned>(state_index),
                static_cast<unsigned>(state.source_offset),
                static_cast<unsigned>(state.record_size),
                static_cast<unsigned>(state.target_hash),
                static_cast<unsigned>(state.object_index),
                static_cast<unsigned>(state.flags),
                static_cast<unsigned>(state.flag_argument),
                state.visibility_candidate ? 1u : 0u,
                static_cast<unsigned>(state.transition),
                state.has_rect_candidate ? 1u : 0u, state.x, state.y,
                state.width, state.height);
            for (std::size_t word = 0; word < state.fi_word_count; ++word) {
                write_line("state=%u fi_word=%u value=0x%08x\n",
                           static_cast<unsigned>(state_index),
                           static_cast<unsigned>(word),
                           static_cast<unsigned>(state.fi_words[word]));
            }
        }
    }
    nfsmw::platform::close_file(file);
    return write_ok;
}

FngUiSummary AssetStore::read_main_menu_fng() {
    return read_frontend_fng("MainMenu.fng");
}

}
