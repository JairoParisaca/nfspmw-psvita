#pragma once

#include "nfsmw/drive/event_catalog.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::drive {

enum class CareerStatus : std::uint8_t {
    Idle,
    Ready,
    Running,
    Complete,
};

struct CareerState {
    std::uint16_t current_event = 0xffffu;
    std::uint32_t completed_mask = 0;
    std::uint16_t wins = 0;
    std::uint16_t attempts = 0;
    CareerStatus status = CareerStatus::Idle;
};

// Fixed-state event progression. It deliberately knows nothing about files,
// rendering or save slots: a Vita frontend can drive it from button events,
// while host tests can complete the same chain deterministically.
class CareerRuntime {
public:
    bool start(const EventCatalog& catalog, std::size_t first_event = 0);
    // Restores only a ready/complete career state. A running race is never
    // resumed from disk; callers must start the event again explicitly.
    bool restore(const EventCatalog& catalog, const CareerState& saved);
    void reset();

    bool begin_event();
    bool complete_event(bool player_won);
    bool unlocked(std::size_t index) const;

    const EventCatalog* catalog() const { return catalog_; }
    const CareerState& state() const { return state_; }
    const EventDescriptor* current_event() const;

private:
    const EventCatalog* catalog_ = nullptr;
    CareerState state_{};
};

} // namespace nfsmw::drive
