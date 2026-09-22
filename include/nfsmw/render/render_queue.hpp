#pragma once

#include "nfsmw/render/software_rasterizer.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::render {

enum class RenderPass : std::uint8_t {
    Opaque,
    Transparent,
};

// A backend-neutral triangle. The queue owns no memory: callers provide a
// bounded storage array, which keeps the Vita frame budget explicit.
struct RenderPrimitive {
    ScreenVertex vertices[3]{};
    TextureView texture{};
    std::uint32_t color = 0xffffffffu;
    std::uint32_t material = 0;
    // Positive-Z world depth: larger values are farther from the camera.
    float depth = 0.0f;
    RenderPass pass = RenderPass::Opaque;
};

class RenderQueue {
public:
    RenderQueue(RenderPrimitive* storage, std::size_t capacity);

    void clear();
    bool submit(const RenderPrimitive& primitive);
    void sort();

    const RenderPrimitive* data() const { return storage_; }
    std::size_t size() const { return size_; }
    std::size_t capacity() const { return capacity_; }
    std::size_t dropped() const { return dropped_; }

private:
    static bool valid(const RenderPrimitive& primitive);
    static bool before(const RenderPrimitive& left,
                       const RenderPrimitive& right);

    RenderPrimitive* storage_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t size_ = 0;
    std::size_t dropped_ = 0;
};

} // namespace nfsmw::render
