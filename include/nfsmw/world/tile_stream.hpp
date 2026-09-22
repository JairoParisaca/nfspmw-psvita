#pragma once

#include <cstddef>

namespace nfsmw::world {

struct TileCoord {
    int x = 0;
    int y = 0;
};

enum class TileLoadStatus {
    Missing,
    Loaded,
    Failed,
};

using TilePayload = void*;
using TileLoadFunction = TileLoadStatus (*)(void* context, TileCoord coord,
                                             std::size_t max_bytes,
                                             TilePayload* payload,
                                             std::size_t* bytes);
using TileUnloadFunction = void (*)(void* context, TilePayload payload);

struct TileStreamConfig {
    unsigned radius = 2;
    unsigned max_loads_per_update = 1;
    std::size_t byte_capacity = 96u * 1024u * 1024u;
};

struct TileSlot {
    bool loaded = false;
    TileCoord coord{};
    TilePayload payload = nullptr;
    std::size_t bytes = 0;
};

struct TileUpdateResult {
    bool success = false;
    bool ready = false;
    bool pending = false;
    unsigned loaded = 0;
    unsigned unloaded = 0;
    std::size_t resident_bytes = 0;
};

// Bounded 5x5-style sector residency. The stream does not know the source
// format: a loader can read original BUN/BIN ranges or a prepared tile pack.
// Startup and teleports fill the available slots; normal movement loads only
// a bounded number of missing sectors per update.
class TileStream {
public:
    TileStream(TileSlot* slots, std::size_t slot_capacity,
               TileStreamConfig config, TileLoadFunction loader,
               TileUnloadFunction unloader, void* context = nullptr);
    ~TileStream();

    TileStream(const TileStream&) = delete;
    TileStream& operator=(const TileStream&) = delete;

    TileUpdateResult update(TileCoord center, bool force_full = false);
    void clear();
    const TileSlot* slot(std::size_t index) const;
    std::size_t slot_capacity() const { return slot_capacity_; }
    std::size_t resident_count() const { return resident_count_; }
    std::size_t resident_bytes() const { return resident_bytes_; }

private:
    bool contains(TileCoord coord) const;
    bool same(TileCoord left, TileCoord right) const;
    bool inside(TileCoord coord, TileCoord center) const;
    TileSlot* free_slot();
    void unload(TileSlot& slot);
    TileLoadStatus load(TileCoord coord, TileUpdateResult& result);

    TileSlot* slots_ = nullptr;
    std::size_t slot_capacity_ = 0;
    TileStreamConfig config_{};
    TileLoadFunction loader_ = nullptr;
    TileUnloadFunction unloader_ = nullptr;
    void* context_ = nullptr;
    std::size_t resident_count_ = 0;
    std::size_t resident_bytes_ = 0;
    TileCoord center_{};
    bool started_ = false;
};

} // namespace nfsmw::world
