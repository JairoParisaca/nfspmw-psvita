#pragma once

#include "nfsmw/render/render_queue.hpp"

#include <cstddef>

namespace nfsmw::render {

using RenderBackendSubmit = bool (*)(void* context,
                                     const RenderPrimitive& primitive);
// Optional fast path for GPU backends. The queue is already sorted by pass
// and material, so a backend can reserve one vertex/index range for the whole
// compatible span and return how many primitives it actually submitted.
using RenderBackendSubmitBatch = std::size_t (*)(
    void* context, const RenderPrimitive* primitives, std::size_t count);

struct RenderBackend {
    RenderBackendSubmit submit = nullptr;
    void* context = nullptr;
    RenderBackendSubmitBatch submit_batch = nullptr;
};

} // namespace nfsmw::render
