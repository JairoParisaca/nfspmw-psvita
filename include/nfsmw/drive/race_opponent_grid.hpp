#pragma once

#include "nfsmw/drive/event_catalog.hpp"
#include "nfsmw/drive/race_opponent_runtime.hpp"

#include <cstddef>

namespace nfsmw::drive {

// The original gameplay records can reference several opponents. Keep the
// Vita runtime bounded while allowing the catalog to expose the whole list.
constexpr std::size_t kRaceOpponentGridCapacity = kOpponentPresetCapacity;

class RaceOpponentGridRuntime final {
public:
    RaceOpponentGridRuntime() = default;

    bool start(const RaceRoute& route, const EventDescriptor* event);
    void stop();
    void update(const VehicleState& player, float player_distance, float dt,
                GroundQuery ground, void* ground_context = nullptr);

    std::size_t count() const { return count_; }
    std::size_t active_count() const;
    bool active() const { return count_ != 0u && opponents_[0].active(); }
    RaceOpponentRuntime& primary() { return opponents_[0]; }
    const RaceOpponentRuntime& primary() const { return opponents_[0]; }
    const RaceOpponentRuntime* opponent(std::size_t index) const;
    const char* preset(std::size_t index) const;

private:
    RaceOpponentRuntime opponents_[kRaceOpponentGridCapacity]{};
    char presets_[kRaceOpponentGridCapacity][24]{};
    std::size_t count_ = 0;
};

} // namespace nfsmw::drive
