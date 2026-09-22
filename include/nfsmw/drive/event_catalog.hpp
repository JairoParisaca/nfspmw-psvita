#pragma once

#include "nfsmw/platform/file.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

enum class EventKind : std::uint8_t {
    Sprint = 0,
    Circuit = 1,
    Pursuit = 2,
};

constexpr std::size_t kOpponentPresetCapacity = 8;

// Source tuning for one authored rival. The fields are deliberately fixed
// size so the catalog can be loaded on Vita without heap allocation.
struct OpponentSourceProfile {
    char preset[24]{};
    std::int32_t skill_level = -1;
    float min_ai_performance = 0.0f;
    float catchup_derivative = 0.0f;
    float catchup_integral = 0.0f;
};

struct EventDescriptor {
    char id[16]{};
    char opponent[24]{};
    char route[64]{};
    EventKind kind = EventKind::Sprint;
    std::uint8_t laps = 1;
    std::uint8_t flags = 0;
    std::uint16_t next_event = 0xffffu;
    std::uint32_t unlock_mask = 0;
    float target_seconds = 0.0f;
    // Optional fields from the original gameplay VPAK. They live in the
    // companion NFP1 sidecar so older NFE1 catalogs remain loadable; v3 adds
    // bounded source tuning for every authored opponent.
    char opponent_preset[24]{};
    std::uint8_t opponent_preset_count = 0;
    char opponent_presets[kOpponentPresetCapacity][24]{};
    std::uint8_t opponent_profile_count = 0;
    OpponentSourceProfile opponent_profiles[kOpponentPresetCapacity]{};
    std::int32_t difficulty_level = -1;
    std::int32_t opponent_skill_level = -1;
    float opponent_min_ai_performance = 0.0f;
    float catchup_derivative = 0.0f;
    float catchup_integral = 0.0f;
    float rival_best_time = 0.0f;
    float initial_player_speed = 0.0f;
    std::uint32_t profile_flags = 0;
    bool profile_valid = false;
};

// Bounded reader for the NFSMW event catalog generated from the installed PC
// gameplay database. The caller owns the fixed descriptor array, so loading a
// malformed catalog cannot allocate or grow the Vita heap.
class EventCatalog {
public:
    EventCatalog(EventDescriptor* events, std::size_t capacity)
        : events_(events), capacity_(capacity) {}

    bool load(const char* path);
    void clear();

    bool loaded() const { return loaded_; }
    std::size_t count() const { return count_; }
    const EventDescriptor* event(std::size_t index) const;
    const EventDescriptor* find(const char* id) const;

private:
    bool read_exact(platform::FileHandle file, void* output,
                    unsigned bytes) const;
    static bool valid_text(const char* text, std::size_t capacity,
                           bool allow_empty);
    static bool valid_route(const char* route, std::size_t capacity);
    bool load_profiles(const char* event_path);

    EventDescriptor* events_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t count_ = 0;
    bool loaded_ = false;
};

} // namespace nfsmw::drive
