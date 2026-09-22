#pragma once

#include "nfsmw/render/render_queue.hpp"

namespace nfsmw::render {

using RenderBackendSubmit = bool (*)(void* context,
                                     const RenderPrimitive& primitive);

struct RenderBackend {
    RenderBackendSubmit submit = nullptr;
    void* context = nullptr;
};

} // namespace nfsmw::render
