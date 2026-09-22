#pragma once

#include "nfsmw/drive/event_catalog.hpp"
#include "nfsmw/drive/race_opponent_runtime.hpp"

namespace nfsmw::drive {

// Converts the optional NFP1 source fields into the bounded controller
// configuration. The mapping is intentionally kept outside the event reader:
// a future catalog can add fields without changing RaceOpponentRuntime.
RaceOpponentConfig opponent_config_for_event(const EventDescriptor* event);

// Applies one bounded authored rival profile while retaining the event-level
// difficulty as the shared baseline. Older NFP versions fall back to the
// event profile, so callers can always use this for a grid slot.
RaceOpponentConfig opponent_config_for_profile(const EventDescriptor* event,
                                               std::size_t index);

} // namespace nfsmw::drive
