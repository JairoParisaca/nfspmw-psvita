#include "nfsmw/drive/event_catalog.hpp"

#include <cmath>
#include <cstring>

namespace nfsmw::drive {
namespace {

constexpr unsigned kHeaderBytes = 12;
constexpr unsigned kRecordBytes = 120;

bool finite(float value) { return std::isfinite(value); }

template <typename T>
T read_value(const unsigned char* bytes) {
    T value{};
    std::memcpy(&value, bytes, sizeof(T));
    return value;
}

} // namespace

void EventCatalog::clear() {
    count_ = 0;
    loaded_ = false;
}

bool EventCatalog::read_exact(platform::FileHandle file, void* output,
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

bool EventCatalog::valid_text(const char* text, std::size_t capacity,
                              bool allow_empty) {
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
    return length < capacity && (allow_empty || length != 0u);
}

bool EventCatalog::valid_route(const char* route, std::size_t capacity) {
    if (!valid_text(route, capacity, false)) {
        return false;
    }
    // Catalog routes are filenames relative to WORLD. Reject traversal and
    // absolute paths before they reach the platform file adapter.
    return route[0] != '/' && route[0] != '\\' &&
           std::strstr(route, "..") == nullptr &&
           std::strchr(route, ':') == nullptr;
}

bool EventCatalog::load(const char* path) {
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
        std::memcmp(header, "NFE1", 4) == 0 &&
        read_value<std::uint32_t>(header + 4) == 1u;
    const std::uint32_t count = read_value<std::uint32_t>(header + 8);
    if (ok && (count == 0u || count > capacity_ || count > 32u)) {
        ok = false;
    }
    unsigned char record[kRecordBytes]{};
    for (std::uint32_t index = 0; ok && index < count; ++index) {
        ok = read_exact(file, record, sizeof(record));
        if (!ok) {
            break;
        }
        EventDescriptor& event = events_[index];
        std::memset(&event, 0, sizeof(event));
        std::memcpy(event.id, record, sizeof(event.id));
        std::memcpy(event.opponent, record + 16, sizeof(event.opponent));
        std::memcpy(event.route, record + 40, sizeof(event.route));
        event.kind = static_cast<EventKind>(record[104]);
        event.laps = record[105];
        event.flags = record[106];
        event.next_event = read_value<std::uint16_t>(record + 108);
        event.unlock_mask = read_value<std::uint32_t>(record + 112);
        event.target_seconds = read_value<float>(record + 116);
        ok = valid_text(event.id, sizeof(event.id), false) &&
             valid_text(event.opponent, sizeof(event.opponent), true) &&
             valid_route(event.route, sizeof(event.route)) &&
             static_cast<std::uint8_t>(event.kind) <=
                 static_cast<std::uint8_t>(EventKind::Pursuit) &&
             event.laps >= 1u &&
             event.laps <= 8u &&
             (event.next_event < count || event.next_event == 0xffffu);
        if (ok) {
            ok = finite(event.target_seconds) &&
                 event.target_seconds >= 0.0f &&
                 event.target_seconds <= 3600.0f;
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

const EventDescriptor* EventCatalog::event(std::size_t index) const {
    return loaded_ && index < count_ ? &events_[index] : nullptr;
}

const EventDescriptor* EventCatalog::find(const char* id) const {
    if (!loaded_ || id == nullptr) {
        return nullptr;
    }
    for (std::size_t index = 0; index < count_; ++index) {
        if (std::strcmp(events_[index].id, id) == 0) {
            return &events_[index];
        }
    }
    return nullptr;
}

} // namespace nfsmw::drive
