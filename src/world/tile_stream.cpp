#include "nfsmw/world/tile_stream.hpp"

#include <cstdlib>

namespace nfsmw::world {

TileStream::TileStream(TileSlot* slots, std::size_t slot_capacity,
                       TileStreamConfig config, TileLoadFunction loader,
                       TileUnloadFunction unloader, void* context)
    : slots_(slots), slot_capacity_(slot_capacity), config_(config),
      loader_(loader), unloader_(unloader), context_(context) {
    if (slots_ != nullptr) {
        for (std::size_t i = 0; i < slot_capacity_; ++i) {
            slots_[i] = {};
        }
    }
    if (config_.radius == 0) {
        config_.radius = 1;
    }
    if (config_.max_loads_per_update == 0) {
        config_.max_loads_per_update = 1;
    }
}

TileStream::~TileStream() { clear(); }

bool TileStream::same(TileCoord left, TileCoord right) const {
    return left.x == right.x && left.y == right.y;
}

bool TileStream::inside(TileCoord coord, TileCoord center) const {
    const int dx = coord.x - center.x;
    const int dy = coord.y - center.y;
    return dx <= static_cast<int>(config_.radius) &&
           dx >= -static_cast<int>(config_.radius) &&
           dy <= static_cast<int>(config_.radius) &&
           dy >= -static_cast<int>(config_.radius);
}

bool TileStream::contains(TileCoord coord) const {
    if (slots_ == nullptr) {
        return false;
    }
    for (std::size_t i = 0; i < slot_capacity_; ++i) {
        if (slots_[i].loaded && same(slots_[i].coord, coord)) {
            return true;
        }
    }
    return false;
}

TileSlot* TileStream::free_slot() {
    if (slots_ == nullptr) {
        return nullptr;
    }
    for (std::size_t i = 0; i < slot_capacity_; ++i) {
        if (!slots_[i].loaded) {
            return &slots_[i];
        }
    }
    return nullptr;
}

void TileStream::unload(TileSlot& slot) {
    if (!slot.loaded) {
        return;
    }
    if (unloader_ != nullptr && slot.payload != nullptr) {
        unloader_(context_, slot.payload);
    }
    resident_bytes_ -= slot.bytes;
    --resident_count_;
    slot = {};
}

TileLoadStatus TileStream::load(TileCoord coord, TileUpdateResult& result) {
    if (loader_ == nullptr) {
        return TileLoadStatus::Failed;
    }
    TileSlot* target = free_slot();
    if (target == nullptr) {
        return TileLoadStatus::Failed;
    }
    TilePayload payload = nullptr;
    std::size_t bytes = 0;
    const std::size_t available = resident_bytes_ < config_.byte_capacity
        ? config_.byte_capacity - resident_bytes_ : 0;
    const TileLoadStatus status = loader_(context_, coord, available,
                                          &payload, &bytes);
    if (status == TileLoadStatus::Missing) {
        return status;
    }
    if (status != TileLoadStatus::Loaded || payload == nullptr || bytes == 0 ||
        bytes > config_.byte_capacity || bytes > available) {
        if (payload != nullptr && unloader_ != nullptr) {
            unloader_(context_, payload);
        }
        return TileLoadStatus::Failed;
    }
    target->loaded = true;
    target->coord = coord;
    target->payload = payload;
    target->bytes = bytes;
    ++resident_count_;
    resident_bytes_ += bytes;
    ++result.loaded;
    result.resident_bytes = resident_bytes_;
    return TileLoadStatus::Loaded;
}

TileUpdateResult TileStream::update(TileCoord center, bool force_full) {
    TileUpdateResult result{};
    if (slots_ == nullptr || slot_capacity_ == 0 || loader_ == nullptr) {
        return result;
    }

    const bool teleport = !started_ || force_full ||
        (std::abs(center.x - center_.x) > 1) ||
        (std::abs(center.y - center_.y) > 1);
    const unsigned load_limit = teleport
        ? static_cast<unsigned>(slot_capacity_)
        : config_.max_loads_per_update;
    unsigned attempted = 0;

    for (std::size_t i = 0; i < slot_capacity_; ++i) {
        if (slots_[i].loaded && !inside(slots_[i].coord, center)) {
            unload(slots_[i]);
            ++result.unloaded;
        }
    }

    for (unsigned ring = 0; ring <= config_.radius; ++ring) {
        for (int dx = -static_cast<int>(ring);
             dx <= static_cast<int>(ring); ++dx) {
            for (int dy = -static_cast<int>(ring);
                 dy <= static_cast<int>(ring); ++dy) {
                if (ring != 0 &&
                    (std::abs(dx) != static_cast<int>(ring) &&
                     std::abs(dy) != static_cast<int>(ring))) {
                    continue;
                }
                const TileCoord coord{center.x + dx, center.y + dy};
                if (contains(coord)) {
                    continue;
                }
                if (attempted >= load_limit) {
                    result.pending = true;
                    continue;
                }
                const TileLoadStatus status = load(coord, result);
                if (status == TileLoadStatus::Missing) {
                    // Missing coordinates are normal at the edge of a sparse
                    // pack. They must not consume the per-update load budget.
                    continue;
                }
                ++attempted;
                if (status != TileLoadStatus::Loaded) {
                    result.success = false;
                    result.resident_bytes = resident_bytes_;
                    return result;
                }
            }
        }
    }
    center_ = center;
    started_ = true;
    result.success = contains(center);
    result.ready = result.success && !result.pending;
    result.resident_bytes = resident_bytes_;
    return result;
}

void TileStream::clear() {
    if (slots_ != nullptr) {
        for (std::size_t i = 0; i < slot_capacity_; ++i) {
            unload(slots_[i]);
        }
    }
    resident_count_ = 0;
    resident_bytes_ = 0;
    started_ = false;
}

const TileSlot* TileStream::slot(std::size_t index) const {
    return slots_ != nullptr && index < slot_capacity_ ? &slots_[index] : nullptr;
}

} // namespace nfsmw::world
