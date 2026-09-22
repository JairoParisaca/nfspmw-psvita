#pragma once

#include "nfsmw/render/render_queue.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::render {

using RenderBackendSubmit = bool (*)(void* context,
                                     const RenderPrimitive& primitive);
// Optional fast path for GPU backends. The queue is already sorted by pass
// and material, so a backend can reserve one vertex/index range for the whole
// compatible span and return how many primitives it actually submitted.
using RenderBackendSubmitBatch = std::size_t (*)(
    void* context, const RenderPrimitive* primitives, std::size_t count);
using RenderBackendSubmitOverlay = void (*)(
    void* context, const std::uint32_t* pixels, unsigned width,
    unsigned height, unsigned pitch);

struct RenderBackend {
    RenderBackendSubmit submit = nullptr;
    void* context = nullptr;
    RenderBackendSubmitBatch submit_batch = nullptr;
    // Optional 2D overlay submitted after the 3D queue. Vita2D uses this for
    // the HUD while the software path keeps drawing it directly to RasterTarget.
    RenderBackendSubmitOverlay submit_overlay = nullptr;
};

} // namespace nfsmw::render
