#include "nfsmw/drive/career_runtime.hpp"

namespace nfsmw::drive {

void CareerRuntime::reset() {
    catalog_ = nullptr;
    state_ = {};
}

bool CareerRuntime::start(const EventCatalog& catalog, std::size_t first_event) {
    reset();
    if (!catalog.loaded() || catalog.count() == 0u ||
        first_event >= catalog.count() || first_event >= 32u) {
        return false;
    }
    catalog_ = &catalog;
    state_.current_event = static_cast<std::uint16_t>(first_event);
    state_.status = CareerStatus::Ready;
    return unlocked(first_event);
}

bool CareerRuntime::restore(const EventCatalog& catalog,
                            const CareerState& saved) {
    if (!catalog.loaded() || catalog.count() == 0u ||
        catalog.count() > 32u) {
        return false;
    }
    const std::uint32_t valid_bits = catalog.count() == 32u
        ? 0xffffffffu : (1u << catalog.count()) - 1u;
    if ((saved.completed_mask & ~valid_bits) != 0u ||
        (saved.current_event != 0xffffu &&
         saved.current_event >= catalog.count())) {
        return false;
    }
    if (saved.current_event == 0xffffu &&
        saved.status != CareerStatus::Complete) {
        return false;
    }
    if (saved.current_event != 0xffffu &&
        saved.status == CareerStatus::Complete) {
        return false;
    }
    catalog_ = &catalog;
    state_ = saved;
    // Disk never resumes a half-finished race. It returns to the event menu.
    if (state_.status == CareerStatus::Running) {
        state_.status = CareerStatus::Ready;
    }
    if (state_.status != CareerStatus::Ready &&
        state_.status != CareerStatus::Complete) {
        reset();
        return false;
    }
    if (state_.current_event != 0xffffu &&
        !unlocked(state_.current_event)) {
        reset();
        return false;
    }
    return true;
}

bool CareerRuntime::unlocked(std::size_t index) const {
    if (catalog_ == nullptr || index >= catalog_->count() || index >= 32u) {
        return false;
    }
    const EventDescriptor* descriptor = catalog_->event(index);
    return descriptor != nullptr &&
           (descriptor->unlock_mask & ~state_.completed_mask) == 0u;
}

const EventDescriptor* CareerRuntime::current_event() const {
    return catalog_ != nullptr && state_.current_event != 0xffffu
        ? catalog_->event(state_.current_event) : nullptr;
}

bool CareerRuntime::begin_event() {
    if (catalog_ == nullptr || state_.status != CareerStatus::Ready ||
        state_.current_event == 0xffffu ||
        !unlocked(state_.current_event)) {
        return false;
    }
    state_.status = CareerStatus::Running;
    return true;
}

bool CareerRuntime::complete_event(bool player_won) {
    if (catalog_ == nullptr || state_.status != CareerStatus::Running ||
        state_.current_event == 0xffffu || state_.current_event >= 32u) {
        return false;
    }
    ++state_.attempts;
    if (!player_won) {
        state_.status = CareerStatus::Ready;
        return true;
    }
    ++state_.wins;
    const std::size_t completed = state_.current_event;
    state_.completed_mask |= 1u << completed;
    const EventDescriptor* descriptor = current_event();
    const std::size_t next = descriptor != nullptr ? descriptor->next_event
                                                   : 0xffffu;
    if (next == 0xffffu || next >= catalog_->count() || !unlocked(next)) {
        state_.current_event = 0xffffu;
        state_.status = CareerStatus::Complete;
    } else {
        state_.current_event = static_cast<std::uint16_t>(next);
        state_.status = CareerStatus::Ready;
    }
    return true;
}

} // namespace nfsmw::drive
