#include "nfsmw/render/render_queue.hpp"

#include <algorithm>
#include <cmath>

namespace nfsmw::render {

RenderQueue::RenderQueue(RenderPrimitive* storage, std::size_t capacity)
    : storage_(storage), capacity_(capacity) {}

void RenderQueue::clear() {
    size_ = 0;
    dropped_ = 0;
}

bool RenderQueue::valid(const RenderPrimitive& primitive) {
    if (!std::isfinite(primitive.depth)) {
        return false;
    }
    for (const ScreenVertex& vertex : primitive.vertices) {
        if (!std::isfinite(vertex.x) || !std::isfinite(vertex.y) ||
            !std::isfinite(vertex.depth) || !std::isfinite(vertex.u) ||
            !std::isfinite(vertex.v)) {
            return false;
        }
    }
    return true;
}

bool RenderQueue::submit(const RenderPrimitive& primitive) {
    if (!valid(primitive) || storage_ == nullptr || size_ >= capacity_) {
        ++dropped_;
        return false;
    }
    storage_[size_++] = primitive;
    return true;
}

bool RenderQueue::before(const RenderPrimitive& left,
                         const RenderPrimitive& right) {
    if (left.pass != right.pass) {
        return left.pass == RenderPass::Opaque;
    }
    // Opaque geometry is grouped by material so a GPU backend can bind fewer
    // textures. Depth testing makes its order otherwise irrelevant.
    if (left.pass == RenderPass::Opaque) {
        if (left.material != right.material) {
            return left.material < right.material;
        }
        return left.depth > right.depth;
    }
    // The world projection uses positive Z, so alpha primitives need the
    // largest depth first (far to near) before blending.
    if (left.depth != right.depth) {
        return left.depth > right.depth;
    }
    return left.material < right.material;
}

void RenderQueue::sort() {
    if (storage_ != nullptr && size_ > 1) {
        std::stable_sort(storage_, storage_ + size_, before);
    }
}

} // namespace nfsmw::render
