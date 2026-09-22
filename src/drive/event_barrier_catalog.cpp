#include "nfsmw/drive/event_barrier_catalog.hpp"

#include <cmath>
#include <cstring>

namespace nfsmw::drive {
namespace {

constexpr unsigned kHeaderBytes = 12;
constexpr unsigned kRecordV1Bytes = 16 + 4 +
    static_cast<unsigned>(kEventBarrierCapacity * sizeof(std::uint32_t)) +
    static_cast<unsigned>(kEventBarrierCapacity * sizeof(std::uint8_t));
constexpr unsigned kRecordV2Bytes = kRecordV1Bytes +
    static_cast<unsigned>(kEventBarrierCapacity * sizeof(float)) +
    static_cast<unsigned>(kEventBarrierCapacity * sizeof(std::uint8_t));

template <typename T>
T read_value(const unsigned char* bytes) {
    T value{};
    std::memcpy(&value, bytes, sizeof(T));
    return value;
}

} // namespace

void EventBarrierCatalog::clear() {
    count_ = 0;
    loaded_ = false;
}

bool EventBarrierCatalog::read_exact(platform::FileHandle file, void* output,
                                     unsigned bytes) const {
    auto* cursor = static_cast<unsigned char*>(output);
    unsigned remaining = bytes;
    while (remaining != 0u) {
        const int amount = platform::read_file(file, cursor, remaining);
        if (amount <= 0 || static_cast<unsigned>(amount) > remaining) {
            return false;
        }
        cursor += amount;
        remaining -= static_cast<unsigned>(amount);
    }
    return true;
}

bool EventBarrierCatalog::valid_text(const char* text, std::size_t capacity) {
    if (text == nullptr || capacity == 0u) {
        return false;
    }
    std::size_t length = 0;
    while (length < capacity && text[length] != '\0') {
        const unsigned char value = static_cast<unsigned char>(text[length]);
        if (value < 0x20u || value > 0x7eu) {
            return false;
        }
        ++length;
    }
    return length < capacity && length != 0u;
}

bool EventBarrierCatalog::load(const char* path) {
    clear();
    if (path == nullptr || events_ == nullptr || capacity_ == 0u) {
        return false;
    }
    const platform::FileHandle file = platform::open_file(
        path, platform::ReadOnly, 0);
    if (file < 0) {
        return false;
    }
    unsigned char header[kHeaderBytes]{};
    bool ok = read_exact(file, header, sizeof(header)) &&
        std::memcmp(header, "NFB1", 4) == 0;
    const std::uint32_t version = read_value<std::uint32_t>(header + 4);
    ok = ok && (version == 1u || version == 2u);
    const std::uint32_t count = read_value<std::uint32_t>(header + 8);
    if (ok && (count == 0u || count > capacity_ || count > 32u)) {
        ok = false;
    }
    const unsigned record_bytes = version == 2u
        ? kRecordV2Bytes : kRecordV1Bytes;
    unsigned char record[kRecordV2Bytes]{};
    for (std::uint32_t index = 0; ok && index < count; ++index) {
        ok = read_exact(file, record, record_bytes);
        if (!ok) {
            break;
        }
        EventBarrierDescriptor& event = events_[index];
        std::memset(&event, 0, sizeof(event));
        std::memcpy(event.event_id, record, sizeof(event.event_id));
        event.count = record[16];
        ok = valid_text(event.event_id, sizeof(event.event_id)) &&
             event.count <= kEventBarrierCapacity;
        for (std::size_t barrier = 0; ok && barrier <
             kEventBarrierCapacity; ++barrier) {
            const unsigned offset = 20u + static_cast<unsigned>(barrier * 4u);
            event.spline_ids[barrier] = read_value<std::uint32_t>(
                record + offset);
            event.active[barrier] = record[20u +
                static_cast<unsigned>(kEventBarrierCapacity * 4u) + barrier];
            ok = event.active[barrier] <= 1u;
            if (barrier < event.count) {
                ok = ok && event.spline_ids[barrier] != 0u;
            }
        }
        if (ok && version == 2u) {
            const unsigned fraction_offset = kRecordV1Bytes;
            const unsigned mapped_offset = fraction_offset +
                static_cast<unsigned>(kEventBarrierCapacity * sizeof(float));
            for (std::size_t barrier = 0; barrier <
                 kEventBarrierCapacity; ++barrier) {
                event.route_fraction[barrier] = read_value<float>(
                    record + fraction_offset + barrier * sizeof(float));
                event.mapped[barrier] = record[mapped_offset + barrier];
                const bool valid_fraction =
                    std::isfinite(event.route_fraction[barrier]) &&
                    event.route_fraction[barrier] >= 0.0f &&
                    event.route_fraction[barrier] <= 1.0f;
                ok = event.mapped[barrier] <= 1u &&
                    (!event.mapped[barrier] || valid_fraction);
                if (!ok) {
                    break;
                }
                if (barrier >= event.count) {
                    event.mapped[barrier] = 0u;
                    event.route_fraction[barrier] = 0.0f;
                }
            }
        }
    }
    unsigned char trailing = 0;
    if (ok) {
        ok = platform::read_file(file, &trailing, 1) == 0;
    }
    platform::close_file(file);
    if (!ok) {
        clear();
        return false;
    }
    count_ = count;
    loaded_ = true;
    return true;
}

const EventBarrierDescriptor* EventBarrierCatalog::event(
    std::size_t index) const {
    return loaded_ && index < count_ ? &events_[index] : nullptr;
}

const EventBarrierDescriptor* EventBarrierCatalog::find(
    const char* event_id) const {
    if (!loaded_ || event_id == nullptr) {
        return nullptr;
    }
    for (std::size_t index = 0; index < count_; ++index) {
        if (std::strcmp(events_[index].event_id, event_id) == 0) {
            return &events_[index];
        }
    }
    return nullptr;
}

} // namespace nfsmw::drive
