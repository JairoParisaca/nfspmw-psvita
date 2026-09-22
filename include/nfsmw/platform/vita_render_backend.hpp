#pragma once

#include "nfsmw/render/render_backend.hpp"

#include <cstddef>
#include <cstdint>

namespace nfsmw::vita {

// Optional Vita2D bridge for the portable RenderBackend queue. The host and
// default Vita builds keep the software path; enabling NFSMW_VITA_GPU lets a
// VitaSDK build upload the same screen primitives to the GXM-backed vita2d
// context without changing world, drive, or asset code.
class VitaRenderBackend final {
public:
    VitaRenderBackend();
    ~VitaRenderBackend();

    VitaRenderBackend(const VitaRenderBackend&) = delete;
    VitaRenderBackend& operator=(const VitaRenderBackend&) = delete;

    bool initialize();
    void shutdown();
    bool begin_frame();
    void end_frame();

    render::RenderBackend backend();
    bool ready() const { return ready_; }
    std::size_t uploaded_textures() const { return uploaded_textures_; }

private:
    struct TextureSlot {
        const std::uint32_t* source = nullptr;
        unsigned width = 0;
        unsigned height = 0;
        void* texture = nullptr;
        std::uint64_t last_used = 0;
    };

    static bool submit_one(void* context,
                           const render::RenderPrimitive& primitive);
    static std::size_t submit_batch(void* context,
                                    const render::RenderPrimitive* primitives,
                                    std::size_t count);
    static void submit_overlay(void* context, const std::uint32_t* pixels,
                               unsigned width, unsigned height,
                               unsigned pitch);
    bool draw(const render::RenderPrimitive& primitive);
    void draw_overlay(const std::uint32_t* pixels, unsigned width,
                      unsigned height, unsigned pitch);
    void* texture_for(render::TextureView view);
    void release_textures();

    static constexpr std::size_t kTextureSlots = 32;
    TextureSlot texture_slots_[kTextureSlots]{};
    void* overlay_texture_ = nullptr;
    unsigned overlay_width_ = 0;
    unsigned overlay_height_ = 0;
    std::uint64_t frame_index_ = 0;
    std::size_t uploaded_textures_ = 0;
    bool ready_ = false;
    bool drawing_ = false;
};

} // namespace nfsmw::vita
