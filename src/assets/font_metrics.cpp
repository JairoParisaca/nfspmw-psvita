#include "asset_store_internal.hpp"
namespace nfsmw::assets {

FontMetricsProbe AssetStore::read_font_metrics(const char* path, const char* font_name) {
    FontMetricsProbe result;
    if (path == nullptr || font_name == nullptr || font_name[0] == '\0') {
        return result;
    }

    const nfsmw::platform::FileHandle file = nfsmw::platform::open_file(path, nfsmw::platform::ReadOnly, 0);
    if (file < 0) {
        return result;
    }
    const std::int64_t file_end = nfsmw::platform::seek_file(file, 0, nfsmw::platform::SeekEnd);
    if (file_end <= 0) {
        nfsmw::platform::close_file(file);
        return result;
    }

    constexpr std::size_t kScanCapacity = 4096;
    constexpr std::size_t kFntfHeaderOffset = 0x80;
    constexpr std::size_t kFntfRecordOffset = 0x90;
    constexpr std::size_t kFntfRecordSize = 16;
    std::uint8_t scan[kScanCapacity]{};
    const std::size_t name_length = std::strlen(font_name);
    std::uint64_t name_offset = 0;
    bool name_found = false;

    // Locate the lower-case resource descriptor first. A language BIN can
    // contain several FNTF resources (Arial, title, numbers, etc.), so using
    // the first FNTF signature would select the wrong font.
    for (std::uint64_t cursor = 0;
         cursor < static_cast<std::uint64_t>(file_end) && !name_found;) {
        const std::size_t requested = std::min<std::size_t>(
            sizeof(scan), static_cast<std::size_t>(file_end) - cursor);
        if (!read_exact_at(file, cursor, scan, requested)) {
            break;
        }
        for (std::size_t i = 0; i + name_length <= requested; ++i) {
            if (std::memcmp(scan + i, font_name, name_length) == 0) {
                name_offset = cursor + i;
                name_found = true;
                break;
            }
        }
        if (name_found || requested <= name_length) {
            break;
        }
        cursor += requested - (name_length - 1);
    }
    if (!name_found) {
        nfsmw::platform::close_file(file);
        return result;
    }

    std::uint64_t fntf_offset = 0;
    const std::uint64_t fntf_search_end = std::min<std::uint64_t>(
        static_cast<std::uint64_t>(file_end), name_offset + 0x4000u);
    for (std::uint64_t cursor = name_offset;
         cursor + 4 <= fntf_search_end && fntf_offset == 0;) {
        const std::size_t requested = std::min<std::size_t>(
            sizeof(scan), static_cast<std::size_t>(fntf_search_end - cursor));
        if (!read_exact_at(file, cursor, scan, requested)) {
            break;
        }
        for (std::size_t i = 0; i + 4 <= requested; ++i) {
            if (scan[i] == 'F' && scan[i + 1] == 'N' &&
                scan[i + 2] == 'T' && scan[i + 3] == 'F') {
                fntf_offset = cursor + i;
                break;
            }
        }
        if (fntf_offset != 0 || requested <= 3) {
            break;
        }
        cursor += requested - 3;
    }
    if (fntf_offset == 0 ||
        fntf_offset + kFntfRecordOffset + kFntfRecordSize >=
            static_cast<std::uint64_t>(file_end)) {
        nfsmw::platform::close_file(file);
        return result;
    }

    std::uint8_t space_record[kFntfRecordSize]{};
    if (read_exact_at(file, fntf_offset + kFntfHeaderOffset, space_record,
                      sizeof(space_record))) {
        // The first FNTF entry is the space metrics block. It has no atlas
        // rectangle; its final u16 is the logical cursor advance.
        result.space_advance = read_u16_le(space_record + 0x0e);
    }

    // FNTF stores a sorted record stream, not a record at every possible
    // byte value. After ASCII (0x21..0x7e), the language fonts continue with
    // codepoints such as 0xa1..0xff. Iterating by codepoint made the parser
    // stop at the first gap (0x7f..0xa0), which silently removed Ã¡, Ã©, Ã­, Ã³,
    // Ãº and Ã± from the atlas.
    constexpr std::size_t kMaxFntfRecords = 512;
    std::uint16_t previous_codepoint = 0;
    bool have_previous_codepoint = false;
    for (std::size_t record_index = 0;
         record_index < kMaxFntfRecords; ++record_index) {
        const std::uint64_t record_offset =
            fntf_offset + kFntfRecordOffset +
            static_cast<std::uint64_t>(record_index) * kFntfRecordSize;
        std::uint8_t record[kFntfRecordSize]{};
        if (record_offset + sizeof(record) >
            static_cast<std::uint64_t>(file_end) ||
            !read_exact_at(file, record_offset, record, sizeof(record))) {
            break;
        }
        const std::uint16_t codepoint = read_u16_le(record);
        if (codepoint == 0 ||
            (have_previous_codepoint && codepoint <= previous_codepoint)) {
            break;
        }
        previous_codepoint = codepoint;
        have_previous_codepoint = true;
        if (codepoint >= kFontGlyphCapacity) {
            continue;
        }
        const std::uint16_t packed_size = read_u16_le(record + 2);
        FontGlyph& glyph = result.glyphs[codepoint];
        glyph.valid = true;
        glyph.codepoint = static_cast<std::uint16_t>(codepoint);
        glyph.width = static_cast<std::uint16_t>(packed_size & 0xffu);
        glyph.height = static_cast<std::uint16_t>(packed_size >> 8u);
        glyph.atlas_x = read_u16_le(record + 4);
        glyph.atlas_y = read_u16_le(record + 6);
        // FNTF stores the vertical top bearing as the first byte of the
        // 0x0a field. It is 4 px for capitals and 8 px for x-height glyphs;
        // descenders keep that same top bearing and extend below the line.
        glyph.top_offset = record[0x0a];
        glyph.advance = read_u16_le(record + 14);
        if (glyph.width == 0 || glyph.height == 0 || glyph.advance == 0) {
            glyph.valid = false;
        } else {
            ++result.glyph_count;
            if (glyph.height > result.line_height) {
                result.line_height = glyph.height;
            }
        }
    }
    nfsmw::platform::close_file(file);
    result.read_ok = result.glyph_count >= 32 && result.space_advance != 0;
    return result;
}

}
