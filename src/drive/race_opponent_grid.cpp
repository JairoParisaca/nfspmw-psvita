#include "nfsmw/drive/race_opponent_grid.hpp"

#include "nfsmw/drive/opponent_profile.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nfsmw::drive {
namespace {

float clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

} // namespace

bool RaceOpponentGridRuntime::start(const RaceRoute& route,
                                    const EventDescriptor* event) {
    stop();
    if (!route.loaded()) {
        return false;
    }
    std::size_t requested = 1u;
    if (event != nullptr && event->profile_valid &&
        event->opponent_preset_count != 0u) {
        requested = event->opponent_preset_count;
    }
    count_ = std::min(requested, kRaceOpponentGridCapacity);
    RaceOpponentConfig base = opponent_config_for_event(event);
    for (std::size_t index = 0; index < count_; ++index) {
        const bool has_authored_profile = event != nullptr &&
            event->profile_valid && index < event->opponent_profile_count;
        RaceOpponentConfig config = has_authored_profile
            ? opponent_config_for_profile(event, index) : base;
        // Place authored opponents behind the primary on neighbouring lanes.
        // Their source speed and catch-up values remain independent; only the
        // bounded formation offsets are synthesized because NFR1 has one
        // route-level start marker.
        const float ordinal = static_cast<float>(index);
        config.start_distance_offset = -ordinal * 8.0f;
        config.start_lateral_offset = (ordinal -
            static_cast<float>(count_ - 1u) * 0.5f) * 3.0f;
        if (!has_authored_profile && index != 0u) {
            const float scale = clamp(1.0f - ordinal * 0.025f,
                                      0.85f, 1.0f);
            config.max_speed *= scale;
            config.min_speed = std::fmin(config.min_speed,
                                         config.max_speed);
            config.lookahead = clamp(config.lookahead + ordinal * 0.2f,
                                     1.0f, 14.0f);
        }
        opponents_[index].set_config(config);
        if (!opponents_[index].start(route)) {
            stop();
            return false;
        }
        if (event != nullptr && event->profile_valid &&
            index < event->opponent_preset_count) {
            std::memcpy(presets_[index], event->opponent_presets[index],
                        sizeof(presets_[index]));
        } else if (event != nullptr && index == 0u) {
            std::memcpy(presets_[index], event->opponent_preset,
                        sizeof(presets_[index]));
        }
    }
    return count_ != 0u;
}

void RaceOpponentGridRuntime::stop() {
    for (std::size_t index = 0; index < kRaceOpponentGridCapacity; ++index) {
        opponents_[index].stop();
        opponents_[index].set_config({});
        std::memset(presets_[index], 0, sizeof(presets_[index]));
    }
    count_ = 0u;
}

void RaceOpponentGridRuntime::update(const VehicleState& player,
                                     float player_distance, float dt,
                                     GroundQuery ground, void* ground_context) {
    for (std::size_t index = 0; index < count_; ++index) {
        opponents_[index].update(player, player_distance, dt, ground,
                                 ground_context);
    }
}

std::size_t RaceOpponentGridRuntime::active_count() const {
    std::size_t active = 0u;
    for (std::size_t index = 0; index < count_; ++index) {
        if (opponents_[index].active()) {
            ++active;
        }
    }
    return active;
}

const RaceOpponentRuntime* RaceOpponentGridRuntime::opponent(
    std::size_t index) const {
    return index < count_ ? &opponents_[index] : nullptr;
}

const char* RaceOpponentGridRuntime::preset(std::size_t index) const {
    return index < count_ ? presets_[index] : "";
}

} // namespace nfsmw::drive
