#pragma once

#include <cstdint>

namespace nfsmw::drive {

struct CareerSaveRecord {
    std::uint32_t sequence = 0;
    char alias[32]{};
    std::uint32_t completed_mask = 0;
    std::uint16_t current_event = 0xffffu;
    std::uint16_t wins = 0;
    std::uint16_t attempts = 0;
    std::uint8_t status = 0;
    // Fixed-size timing table for the first career events. A zero means that
    // the event has no recorded finish yet; the on-disk record remains 80 B.
    std::uint32_t best_time_ms[5]{};
};

enum class CareerStoreStatus : std::uint8_t {
    Loaded,
    Missing,
    Invalid,
};

// Two-slot, CRC-protected career persistence. The store never imports PC
// saves and keeps its file format independent from CareerRuntime, so a menu
// can migrate or replace the progression layer without changing simulation.
class CareerStore {
public:
    CareerStoreStatus load(const char* directory,
                           CareerSaveRecord& record) const;
    bool save(const char* directory, const CareerSaveRecord& record) const;
    bool record_time(const char* directory, unsigned event_index,
                     std::uint32_t milliseconds,
                     CareerSaveRecord& updated) const;

private:
    static constexpr unsigned kRecordBytes = 80;
    static bool valid(const CareerSaveRecord& record);
    static std::uint32_t crc(const std::uint8_t* bytes, unsigned count);
    static bool path_for(char* output, unsigned capacity,
                         const char* directory, unsigned slot);
    static int read_slot(const char* directory, unsigned slot,
                         CareerSaveRecord& record);
};

} // namespace nfsmw::drive
