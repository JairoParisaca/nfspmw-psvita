#include "nfsmw/drive/opponent_profile.hpp"

#include <algorithm>
#include <cmath>

namespace nfsmw::drive {
namespace {

float clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

} // namespace

RaceOpponentConfig opponent_config_for_event(const EventDescriptor* event) {
    RaceOpponentConfig config{};
    if (event == nullptr || !event->profile_valid) {
        return config;
    }
    if (event->difficulty_level >= 0) {
        const float difficulty = clamp(
            static_cast<float>(event->difficulty_level), 0.0f, 100.0f);
        config.max_speed *= clamp(0.90f + difficulty * 0.0015f,
                                  0.90f, 1.12f);
        config.lookahead = clamp(11.0f - difficulty * 0.025f,
                                 7.0f, 11.0f);
    }
    if (event->opponent_skill_level >= 0) {
        const float skill = clamp(
            static_cast<float>(event->opponent_skill_level), 0.0f, 100.0f);
        config.steering_gain = clamp(2.15f + skill * 0.006f,
                                     2.15f, 2.75f);
        config.min_speed = clamp(7.0f + skill * 0.035f,
                                 7.0f, config.max_speed);
    }
    if (std::isfinite(event->opponent_min_ai_performance) &&
        event->opponent_min_ai_performance > 0.0f) {
        const float performance = clamp(
            event->opponent_min_ai_performance, 0.0f, 1.0f);
        config.max_speed *= 0.94f + performance * 0.10f;
        config.min_speed = std::fmin(config.max_speed,
                                     config.min_speed + performance * 2.0f);
    }
    config.source_catchup_derivative = event->catchup_derivative;
    config.source_catchup_integral = event->catchup_integral;
    return config;
}

} // namespace nfsmw::drive
