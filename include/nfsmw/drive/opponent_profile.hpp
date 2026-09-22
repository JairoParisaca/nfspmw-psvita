#pragma once

#include "nfsmw/drive/event_catalog.hpp"
#include "nfsmw/drive/race_opponent_runtime.hpp"

namespace nfsmw::drive {

// Converts the optional NFP1 source fields into the bounded controller
// configuration. The mapping is intentionally kept outside the event reader:
// a future catalog can add fields without changing RaceOpponentRuntime.
RaceOpponentConfig opponent_config_for_event(const EventDescriptor* event);

} // namespace nfsmw::drive
