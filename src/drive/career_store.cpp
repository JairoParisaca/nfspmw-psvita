#include "nfsmw/drive/career_store.hpp"

#include "nfsmw/platform/file.hpp"

#include <cstdio>
#include <cstring>

namespace nfsmw::drive {
namespace {

template <typename T>
T read_value(const std::uint8_t* bytes) {
    T value{};
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

template <typename T>
void write_value(std::uint8_t* bytes, T value) {
    std::memcpy(bytes, &value, sizeof(value));
}

bool read_exact(platform::FileHandle file, std::uint8_t* bytes,
                unsigned count) {
    unsigned offset = 0;
    while (offset < count) {
        const int amount = platform::read_file(file, bytes + offset,
                                               count - offset);
        if (amount <= 0 || static_cast<unsigned>(amount) > count - offset) {
            return false;
        }
        offset += static_cast<unsigned>(amount);
    }
    return true;
}

bool write_exact(platform::FileHandle file, const std::uint8_t* bytes,
                 unsigned count) {
    unsigned offset = 0;
    while (offset < count) {
        const int amount = platform::write_file(file, bytes + offset,
                                                count - offset);
        if (amount <= 0 || static_cast<unsigned>(amount) > count - offset) {
            return false;
        }
        offset += static_cast<unsigned>(amount);
    }
    return true;
}

} // namespace

bool CareerStore::valid(const CareerSaveRecord& record) {
    if ((record.current_event >= 32u && record.current_event != 0xffffu) ||
        record.status > 3u) {
        return false;
    }
    for (const std::uint32_t time : record.best_time_ms) {
        if (time > 3600000u) return false;
    }
    std::size_t length = 0;
    while (length < sizeof(record.alias) && record.alias[length] != '\0') {
        const unsigned char value =
            static_cast<unsigned char>(record.alias[length]);
        if (value < 0x20u || value > 0x7eu) return false;
        ++length;
    }
    return length != 0u && length < sizeof(record.alias);
}

std::uint32_t CareerStore::crc(const std::uint8_t* bytes, unsigned count) {
    std::uint32_t value = 0xffffffffu;
    for (unsigned index = 0; index < count; ++index) {
        value ^= bytes[index];
        for (unsigned bit = 0; bit < 8u; ++bit) {
            value = (value >> 1u) ^
                (0xedb88320u & static_cast<std::uint32_t>(-
                    static_cast<std::int32_t>(value & 1u)));
        }
    }
    return ~value;
}

bool CareerStore::path_for(char* output, unsigned capacity,
                           const char* directory, unsigned slot) {
    if (output == nullptr || capacity == 0u || directory == nullptr ||
        directory[0] == '\0' || slot > 1u) {
        return false;
    }
    const int written = std::snprintf(output, capacity,
                                      "%s/career-%u.nfs", directory, slot);
    return written > 0 && static_cast<unsigned>(written) < capacity;
}

int CareerStore::read_slot(const char* directory, unsigned slot,
                           CareerSaveRecord& record) {
    char path[256]{};
    if (!path_for(path, sizeof(path), directory, slot)) return -1;
    const platform::FileHandle file = platform::open_file(
        path, platform::ReadOnly, 0);
    if (file < 0) return 1;
    std::uint8_t bytes[kRecordBytes]{};
    const bool ok = read_exact(file, bytes, sizeof(bytes)) &&
        platform::read_file(file, bytes, 1u) == 0;
    platform::close_file(file);
    if (!ok || std::memcmp(bytes, "NFS1", 4) != 0 ||
        read_value<std::uint32_t>(bytes + 4) != 1u ||
        read_value<std::uint32_t>(bytes + 76) != crc(bytes, 76u)) {
        return -1;
    }
    CareerSaveRecord candidate{};
    candidate.sequence = read_value<std::uint32_t>(bytes + 8);
    candidate.completed_mask = read_value<std::uint32_t>(bytes + 12);
    candidate.current_event = read_value<std::uint16_t>(bytes + 16);
    candidate.wins = read_value<std::uint16_t>(bytes + 18);
    candidate.attempts = read_value<std::uint16_t>(bytes + 20);
    candidate.status = bytes[22];
    std::memcpy(candidate.alias, bytes + 24, sizeof(candidate.alias));
    for (unsigned index = 0; index < 5u; ++index) {
        candidate.best_time_ms[index] =
            read_value<std::uint32_t>(bytes + 56u + index * 4u);
    }
    if (candidate.sequence == 0u || !valid(candidate)) return -1;
    record = candidate;
    return 0;
}

CareerStoreStatus CareerStore::load(const char* directory,
                                    CareerSaveRecord& record) const {
    record = {};
    CareerSaveRecord first{};
    CareerSaveRecord second{};
    const int first_status = read_slot(directory, 0u, first);
    const int second_status = read_slot(directory, 1u, second);
    if (first_status == 1 && second_status == 1) {
        return CareerStoreStatus::Missing;
    }
    if (first_status != 0 && second_status != 0) {
        return CareerStoreStatus::Invalid;
    }
    record = first_status == 0 &&
        (second_status != 0 || first.sequence >= second.sequence)
        ? first : second;
    return CareerStoreStatus::Loaded;
}

bool CareerStore::save(const char* directory,
                       const CareerSaveRecord& requested) const {
    if (directory == nullptr || directory[0] == '\0' ||
        !valid(requested) || !platform::make_directory(directory)) {
        return false;
    }
    CareerSaveRecord first{};
    CareerSaveRecord second{};
    const int first_status = read_slot(directory, 0u, first);
    const int second_status = read_slot(directory, 1u, second);
    // Never replace a slot that failed validation. Keeping the corrupt file
    // makes recovery and diagnosis possible instead of silently destroying
    // the only copy that might still be recoverable by a future migrator.
    if (first_status < 0 || second_status < 0) return false;
    const bool have_first = first_status == 0;
    const bool have_second = second_status == 0;
    unsigned target = 0u;
    std::uint32_t sequence = 0u;
    if (have_first && (!have_second || first.sequence >= second.sequence)) {
        target = 1u;
        sequence = first.sequence;
    } else if (have_second) {
        target = 0u;
        sequence = second.sequence;
    }
    if (sequence == 0xffffffffu) return false;

    std::uint8_t bytes[kRecordBytes]{};
    std::memcpy(bytes, "NFS1", 4);
    write_value<std::uint32_t>(bytes + 4, 1u);
    write_value<std::uint32_t>(bytes + 8, sequence + 1u);
    write_value<std::uint32_t>(bytes + 12, requested.completed_mask);
    write_value<std::uint16_t>(bytes + 16, requested.current_event);
    write_value<std::uint16_t>(bytes + 18, requested.wins);
    write_value<std::uint16_t>(bytes + 20, requested.attempts);
    bytes[22] = requested.status;
    std::memcpy(bytes + 24, requested.alias, sizeof(requested.alias));
    for (unsigned index = 0; index < 5u; ++index) {
        write_value<std::uint32_t>(bytes + 56u + index * 4u,
                                   requested.best_time_ms[index]);
    }
    write_value<std::uint32_t>(bytes + 76, crc(bytes, 76u));
    char path[256]{};
    if (!path_for(path, sizeof(path), directory, target)) return false;
    const platform::FileHandle file = platform::open_file(
        path, platform::WriteOnly | platform::Create | platform::Truncate,
        0666);
    if (file < 0) return false;
    const bool written = write_exact(file, bytes, sizeof(bytes));
    const bool closed = platform::close_file(file) == 0;
    if (!written || !closed) return false;
    CareerSaveRecord check{};
    return read_slot(directory, target, check) == 0 &&
           check.sequence == sequence + 1u &&
           check.completed_mask == requested.completed_mask &&
           std::strcmp(check.alias, requested.alias) == 0;
}

bool CareerStore::record_time(const char* directory, unsigned event_index,
                              std::uint32_t milliseconds,
                              CareerSaveRecord& updated) const {
    updated = {};
    if (event_index >= 5u || milliseconds == 0u ||
        milliseconds > 3600000u) {
        return false;
    }
    CareerSaveRecord current{};
    if (load(directory, current) != CareerStoreStatus::Loaded) return false;
    const std::uint32_t previous = current.best_time_ms[event_index];
    if (previous != 0u && previous <= milliseconds) {
        updated = current;
        return true;
    }
    current.best_time_ms[event_index] = milliseconds;
    if (!save(directory, current)) return false;
    return load(directory, updated) == CareerStoreStatus::Loaded &&
           updated.best_time_ms[event_index] == milliseconds;
}

} // namespace nfsmw::drive
