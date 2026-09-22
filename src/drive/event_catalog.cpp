#include "nfsmw/drive/event_catalog.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace nfsmw::drive {
namespace {

constexpr unsigned kHeaderBytes = 12;
constexpr unsigned kRecordBytes = 120;
constexpr unsigned kProfileRecordV1Bytes = 72;
constexpr unsigned kProfileRecordV2Bytes = 244;
constexpr unsigned kProfileRecordV3Bytes = 372;
constexpr unsigned kOpponentProfileV3Bytes = 40;

bool finite(float value) { return std::isfinite(value); }

template <typename T>
T read_value(const unsigned char* bytes) {
    T value{};
    std::memcpy(&value, bytes, sizeof(T));
    return value;
}

} // namespace

void EventCatalog::clear() {
    count_ = 0;
    loaded_ = false;
}

bool EventCatalog::read_exact(platform::FileHandle file, void* output,
                              unsigned bytes) const {
    auto* cursor = static_cast<unsigned char*>(output);
    unsigned remaining = bytes;
    while (remaining != 0u) {
        const int amount = platform::read_file(file, cursor, remaining);
        if (amount <= 0 || static_cast<unsigned>(amount) > remaining) {
            return false;
        }
        cursor += amount;
        remaining -= static_cast<unsigned>(amount);
    }
    return true;
}

bool EventCatalog::valid_text(const char* text, std::size_t capacity,
                              bool allow_empty) {
    if (text == nullptr || capacity == 0u) {
        return false;
    }
    std::size_t length = 0;
    while (length < capacity && text[length] != '\0') {
        const unsigned char value = static_cast<unsigned char>(text[length]);
        if (value < 0x20u || value > 0x7eu) {
            return false;
        }
        ++length;
    }
    return length < capacity && (allow_empty || length != 0u);
}

bool EventCatalog::valid_route(const char* route, std::size_t capacity) {
    if (!valid_text(route, capacity, false)) {
        return false;
    }
    // Catalog routes are filenames relative to WORLD. Reject traversal and
    // absolute paths before they reach the platform file adapter.
    return route[0] != '/' && route[0] != '\\' &&
           std::strstr(route, "..") == nullptr &&
           std::strchr(route, ':') == nullptr;
}

bool EventCatalog::load_profiles(const char* event_path) {
    if (event_path == nullptr || !loaded_ || count_ == 0u) {
        return false;
    }
    char profile_path[512]{};
    const std::size_t length = std::strlen(event_path);
    if (length == 0u || length + 1u >= sizeof(profile_path)) {
        return false;
    }
    std::memcpy(profile_path, event_path, length + 1u);
    char* slash = std::strrchr(profile_path, '/');
    char* backslash = std::strrchr(profile_path, '\\');
    if (backslash != nullptr && (slash == nullptr || backslash > slash)) {
        slash = backslash;
    }
    if (slash == nullptr) {
        std::snprintf(profile_path, sizeof(profile_path), "events.nfp");
    } else {
        slash[1] = '\0';
        const std::size_t prefix_length = std::strlen(profile_path);
        const int written = std::snprintf(profile_path + prefix_length,
                                          sizeof(profile_path) - prefix_length,
                                          "events.nfp");
        if (written <= 0 || static_cast<std::size_t>(written) >=
                                 sizeof(profile_path) - prefix_length) {
            return false;
        }
    }
    const platform::FileHandle file = platform::open_file(
        profile_path, platform::ReadOnly, 0);
    if (file < 0) {
        // NFP1 is optional for older generated packs.
        return true;
    }
    unsigned char header[kHeaderBytes]{};
    bool ok = read_exact(file, header, sizeof(header)) &&
        std::memcmp(header, "NFP1", 4) == 0;
    const std::uint32_t version = read_value<std::uint32_t>(header + 4);
    ok = ok && (version == 1u || version == 2u || version == 3u);
    const std::uint32_t count = read_value<std::uint32_t>(header + 8);
    if (ok && (count == 0u || count > count_ || count > 32u)) {
        ok = false;
    }
    const unsigned record_bytes = version == 3u
        ? kProfileRecordV3Bytes : version == 2u
            ? kProfileRecordV2Bytes : kProfileRecordV1Bytes;
    unsigned char record[kProfileRecordV3Bytes]{};
    for (std::uint32_t index = 0; ok && index < count; ++index) {
        std::memset(record, 0, sizeof(record));
        ok = read_exact(file, record, record_bytes);
        if (!ok) {
            break;
        }
        char id[16]{};
        char preset[24]{};
        std::memcpy(id, record, sizeof(id));
        std::uint32_t preset_count = 0;
        if (version == 1u) {
            std::memcpy(preset, record + 16, sizeof(preset));
            preset_count = preset[0] == '\0' ? 0u : 1u;
        } else {
            preset_count = read_value<std::uint32_t>(record + 16);
            if (preset_count > kOpponentPresetCapacity) {
                ok = false;
                break;
            }
            if (version == 2u && preset_count != 0u) {
                std::memcpy(preset, record + 20, sizeof(preset));
            }
        }
        const unsigned difficulty_offset = version == 3u ? 340u :
            version == 2u ? 212u : 40u;
        const std::int32_t difficulty =
            read_value<std::int32_t>(record + difficulty_offset);
        const unsigned skill_offset = version == 3u ? 344u :
            version == 2u ? 216u : 44u;
        const unsigned minimum_ai_offset = version == 3u ? 348u :
            version == 2u ? 220u : 48u;
        const unsigned derivative_offset = version == 3u ? 352u :
            version == 2u ? 224u : 52u;
        const unsigned integral_offset = version == 3u ? 356u :
            version == 2u ? 228u : 56u;
        const unsigned rival_best_offset = version == 3u ? 360u :
            version == 2u ? 232u : 60u;
        const unsigned initial_speed_offset = version == 3u ? 364u :
            version == 2u ? 236u : 64u;
        const unsigned flags_offset = version == 3u ? 368u :
            version == 2u ? 240u : 68u;
        const std::int32_t skill =
            read_value<std::int32_t>(record + skill_offset);
        const float minimum_ai =
            read_value<float>(record + minimum_ai_offset);
        const float catchup_derivative =
            read_value<float>(record + derivative_offset);
        const float catchup_integral =
            read_value<float>(record + integral_offset);
        const float rival_best =
            read_value<float>(record + rival_best_offset);
        const float initial_speed =
            read_value<float>(record + initial_speed_offset);
        const std::uint32_t flags =
            read_value<std::uint32_t>(record + flags_offset);
        if (!valid_text(id, sizeof(id), false) ||
            (version != 3u && preset_count != 0u &&
             !valid_text(preset, sizeof(preset), false)) ||
            difficulty < -1 || difficulty > 1000 || skill < -1 ||
            skill > 1000 || !finite(minimum_ai) || minimum_ai < 0.0f ||
            minimum_ai > 1.0f || !finite(catchup_derivative) ||
            std::fabs(catchup_derivative) > 100.0f ||
            !finite(catchup_integral) || std::fabs(catchup_integral) > 100.0f ||
            !finite(rival_best) || rival_best < 0.0f || rival_best > 3600.0f ||
            !finite(initial_speed) || initial_speed < 0.0f ||
            initial_speed > 300.0f || (flags & ~3u) != 0u) {
            ok = false;
            break;
        }
        char presets[kOpponentPresetCapacity][24]{};
        if (version == 1u) {
            if (preset_count != 0u) {
                std::memcpy(presets[0], preset, sizeof(presets[0]));
            }
        } else if (version == 2u) {
            for (std::uint32_t preset_index = 0;
                 preset_index < preset_count; ++preset_index) {
                const unsigned offset = 20u + preset_index * 24u;
                std::memcpy(presets[preset_index], record + offset,
                            sizeof(presets[preset_index]));
                if (!valid_text(presets[preset_index],
                                sizeof(presets[preset_index]), false)) {
                    ok = false;
                    break;
                }
            }
            if (!ok) {
                break;
            }
        } else {
            for (std::uint32_t profile_index = 0;
                 profile_index < preset_count; ++profile_index) {
                const unsigned offset = 20u + profile_index *
                    kOpponentProfileV3Bytes;
                std::memcpy(presets[profile_index], record + offset,
                            sizeof(presets[profile_index]));
                if (!valid_text(presets[profile_index],
                                sizeof(presets[profile_index]), true)) {
                    ok = false;
                    break;
                }
                const std::int32_t profile_skill =
                    read_value<std::int32_t>(record + offset + 24u);
                const float profile_minimum_ai =
                    read_value<float>(record + offset + 28u);
                const float profile_derivative =
                    read_value<float>(record + offset + 32u);
                const float profile_integral =
                    read_value<float>(record + offset + 36u);
                if (profile_skill < -1 || profile_skill > 1000 ||
                    !finite(profile_minimum_ai) || profile_minimum_ai < 0.0f ||
                    profile_minimum_ai > 1.0f || !finite(profile_derivative) ||
                    std::fabs(profile_derivative) > 100.0f ||
                    !finite(profile_integral) ||
                    std::fabs(profile_integral) > 100.0f) {
                    ok = false;
                    break;
                }
            }
            if (!ok) {
                break;
            }
            if (preset_count != 0u) {
                std::memcpy(preset, presets[0], sizeof(preset));
            }
        }
        EventDescriptor* target = nullptr;
        for (std::size_t event_index = 0; event_index < count_; ++event_index) {
            if (std::strcmp(events_[event_index].id, id) == 0) {
                target = &events_[event_index];
                break;
            }
        }
        if (target == nullptr) {
            ok = false;
            break;
        }
        std::memcpy(target->opponent_preset, preset,
                    sizeof(target->opponent_preset));
        target->opponent_preset_count = static_cast<std::uint8_t>(preset_count);
        std::memcpy(target->opponent_presets, presets,
                    sizeof(target->opponent_presets));
        target->opponent_profile_count = static_cast<std::uint8_t>(preset_count);
        std::memset(target->opponent_profiles, 0,
                    sizeof(target->opponent_profiles));
        for (std::uint32_t profile_index = 0;
             profile_index < preset_count; ++profile_index) {
            OpponentSourceProfile& profile =
                target->opponent_profiles[profile_index];
            std::memcpy(profile.preset, presets[profile_index],
                        sizeof(profile.preset));
            if (version == 3u) {
                const unsigned offset = 20u + profile_index *
                    kOpponentProfileV3Bytes;
                profile.skill_level = read_value<std::int32_t>(
                    record + offset + 24u);
                profile.min_ai_performance = read_value<float>(
                    record + offset + 28u);
                profile.catchup_derivative = read_value<float>(
                    record + offset + 32u);
                profile.catchup_integral = read_value<float>(
                    record + offset + 36u);
            } else if (profile_index == 0u || version == 2u) {
                profile.skill_level = skill;
                profile.min_ai_performance = minimum_ai;
                profile.catchup_derivative = catchup_derivative;
                profile.catchup_integral = catchup_integral;
            }
        }
        target->difficulty_level = difficulty;
        target->opponent_skill_level = skill;
        target->opponent_min_ai_performance = minimum_ai;
        target->catchup_derivative = catchup_derivative;
        target->catchup_integral = catchup_integral;
        target->rival_best_time = rival_best;
        target->initial_player_speed = initial_speed;
        target->profile_flags = flags;
        target->profile_valid = true;
    }
    unsigned char trailing = 0;
    if (ok) {
        ok = platform::read_file(file, &trailing, 1) == 0;
    }
    platform::close_file(file);
    if (!ok) {
        for (std::size_t index = 0; index < count_; ++index) {
            events_[index].opponent_preset[0] = '\0';
            events_[index].opponent_preset_count = 0;
            std::memset(events_[index].opponent_presets, 0,
                        sizeof(events_[index].opponent_presets));
            events_[index].opponent_profile_count = 0;
            std::memset(events_[index].opponent_profiles, 0,
                        sizeof(events_[index].opponent_profiles));
            events_[index].difficulty_level = -1;
            events_[index].opponent_skill_level = -1;
            events_[index].opponent_min_ai_performance = 0.0f;
            events_[index].catchup_derivative = 0.0f;
            events_[index].catchup_integral = 0.0f;
            events_[index].rival_best_time = 0.0f;
            events_[index].initial_player_speed = 0.0f;
            events_[index].profile_flags = 0;
            events_[index].profile_valid = false;
        }
    }
    return ok;
}

bool EventCatalog::load(const char* path) {
    clear();
    if (path == nullptr || events_ == nullptr || capacity_ == 0u) {
        return false;
    }
    const platform::FileHandle file = platform::open_file(
        path, platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    unsigned char header[kHeaderBytes]{};
    bool ok = read_exact(file, header, sizeof(header)) &&
        std::memcmp(header, "NFE1", 4) == 0 &&
        read_value<std::uint32_t>(header + 4) == 1u;
    const std::uint32_t count = read_value<std::uint32_t>(header + 8);
    if (ok && (count == 0u || count > capacity_ || count > 32u)) {
        ok = false;
    }
    unsigned char record[kRecordBytes]{};
    for (std::uint32_t index = 0; ok && index < count; ++index) {
        ok = read_exact(file, record, sizeof(record));
        if (!ok) {
            break;
        }
        EventDescriptor& event = events_[index];
        std::memset(&event, 0, sizeof(event));
        std::memcpy(event.id, record, sizeof(event.id));
        std::memcpy(event.opponent, record + 16, sizeof(event.opponent));
        std::memcpy(event.route, record + 40, sizeof(event.route));
        event.kind = static_cast<EventKind>(record[104]);
        event.laps = record[105];
        event.flags = record[106];
        event.next_event = read_value<std::uint16_t>(record + 108);
        event.unlock_mask = read_value<std::uint32_t>(record + 112);
        event.target_seconds = read_value<float>(record + 116);
        ok = valid_text(event.id, sizeof(event.id), false) &&
             valid_text(event.opponent, sizeof(event.opponent), true) &&
             valid_route(event.route, sizeof(event.route)) &&
             static_cast<std::uint8_t>(event.kind) <=
                 static_cast<std::uint8_t>(EventKind::Pursuit) &&
             event.laps >= 1u &&
             event.laps <= 8u &&
             (event.next_event < count || event.next_event == 0xffffu);
        if (ok) {
            ok = finite(event.target_seconds) &&
                 event.target_seconds >= 0.0f &&
                 event.target_seconds <= 3600.0f;
        }
    }
    unsigned char trailing = 0;
    if (ok) {
        ok = platform::read_file(file, &trailing, 1) == 0;
    }
    platform::close_file(file);
    if (!ok) {
        clear();
        return false;
    }
    count_ = count;
    loaded_ = true;
    (void)load_profiles(path);
    return true;
}

const EventDescriptor* EventCatalog::event(std::size_t index) const {
    return loaded_ && index < count_ ? &events_[index] : nullptr;
}

const EventDescriptor* EventCatalog::find(const char* id) const {
    if (!loaded_ || id == nullptr) {
        return nullptr;
    }
    for (std::size_t index = 0; index < count_; ++index) {
        if (std::strcmp(events_[index].id, id) == 0) {
            return &events_[index];
        }
    }
    return nullptr;
}

} // namespace nfsmw::drive
