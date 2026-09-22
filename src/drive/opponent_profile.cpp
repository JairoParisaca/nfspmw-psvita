#include "nfsmw/drive/opponent_profile.hpp"

#include <algorithm>
#include <cmath>

namespace nfsmw::drive {
namespace {

float clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

RaceOpponentConfig config_from_values(int difficulty_level,
                                      int skill_level,
                                      float minimum_ai,
                                      float catchup_derivative,
                                      float catchup_integral) {
    RaceOpponentConfig config{};
    if (difficulty_level >= 0) {
        const float difficulty = clamp(
            static_cast<float>(difficulty_level), 0.0f, 100.0f);
        config.max_speed *= clamp(0.90f + difficulty * 0.0015f,
                                  0.90f, 1.12f);
        config.lookahead = clamp(11.0f - difficulty * 0.025f,
                                 7.0f, 11.0f);
    }
    if (skill_level >= 0) {
        const float skill = clamp(static_cast<float>(skill_level),
                                  0.0f, 100.0f);
        config.steering_gain = clamp(2.15f + skill * 0.006f,
                                     2.15f, 2.75f);
        config.min_speed = clamp(7.0f + skill * 0.035f,
                                 7.0f, config.max_speed);
    }
    if (std::isfinite(minimum_ai) && minimum_ai > 0.0f) {
        const float performance = clamp(minimum_ai, 0.0f, 1.0f);
        config.max_speed *= 0.94f + performance * 0.10f;
        config.min_speed = std::fmin(config.max_speed,
                                     config.min_speed + performance * 2.0f);
    }
    config.source_catchup_derivative = catchup_derivative;
    config.source_catchup_integral = catchup_integral;
    return config;
}

} // namespace

RaceOpponentConfig opponent_config_for_event(const EventDescriptor* event) {
    if (event == nullptr || !event->profile_valid) {
        return {};
    }
    RaceOpponentConfig config = config_from_values(event->difficulty_level,
                              event->opponent_skill_level,
                              event->opponent_min_ai_performance,
                              event->catchup_derivative,
                              event->catchup_integral);
    config.laps = event->laps;
    return config;
}

RaceOpponentConfig opponent_config_for_profile(const EventDescriptor* event,
                                               std::size_t index) {
    if (event == nullptr || !event->profile_valid ||
        index >= event->opponent_profile_count) {
        return opponent_config_for_event(event);
    }
    const OpponentSourceProfile& profile = event->opponent_profiles[index];
    const int skill = profile.skill_level >= 0
        ? profile.skill_level : event->opponent_skill_level;
    const float minimum_ai = profile.min_ai_performance > 0.0f
        ? profile.min_ai_performance : event->opponent_min_ai_performance;
    RaceOpponentConfig config = config_from_values(
        event->difficulty_level, skill, minimum_ai,
        profile.catchup_derivative, profile.catchup_integral);
    config.laps = event->laps;
    return config;
}

} // namespace nfsmw::drive
