#pragma once
#include <algorithm>

namespace nfsmw::render {
// Count work in triangles throughout the pipeline, including rejected geometry.
// This is independent of the software/GXM backend and cannot wrap on exhaustion.
class TriangleBudget {
public:
    explicit TriangleBudget(unsigned limit) : remaining_(limit) {}
    unsigned take_indices(unsigned index_count) {
        const unsigned count = std::min(index_count / 3u, remaining_);
        remaining_ -= count;
        return count;
    }
    unsigned remaining() const { return remaining_; }
private:
    unsigned remaining_;
};
} // namespace nfsmw::render
