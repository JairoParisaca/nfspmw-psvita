#include "nfsmw/platform/vita_render_backend.hpp"

#include <psp2/gxm.h>
#include <vita2d.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nfsmw::vita {
namespace {

constexpr std::size_t kBatchVertices = 64u * 3u;

float gpu_depth(float reciprocal_depth) {
    if (!std::isfinite(reciprocal_depth)) {
        return 1.0f;
    }
    // RenderPrimitive stores reciprocal Z because the software target uses
    // larger values as nearer. Vita2D's default orthographic path expects a
    // normalized positive Z where smaller values are nearer.
    return 1.0f - std::clamp(reciprocal_depth * 0.5f, 0.0f, 0.99f);
}

vita2d_texture_vertex make_textured_vertex(
    const render::ScreenVertex& source) {
    return {source.x, source.y, gpu_depth(source.depth), source.u, source.v};
}

vita2d_color_vertex make_color_vertex(const render::ScreenVertex& source,
                                      std::uint32_t color) {
    return {source.x, source.y, gpu_depth(source.depth), color};
}

bool same_texture(render::TextureView left, render::TextureView right) {
    return left.pixels == right.pixels && left.width == right.width &&
           left.height == right.height;
}

void set_depth_state(bool test, bool write) {
    SceGxmContext* context = vita2d_get_context();
    if (context == nullptr) {
        return;
    }
    const SceGxmDepthFunc function = test
        ? SCE_GXM_DEPTH_FUNC_LESS_EQUAL : SCE_GXM_DEPTH_FUNC_ALWAYS;
    sceGxmSetFrontDepthFunc(context, function);
    sceGxmSetBackDepthFunc(context, function);
    sceGxmSetFrontDepthWriteEnable(
        context, write ? SCE_GXM_DEPTH_WRITE_ENABLED
                       : SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetBackDepthWriteEnable(
        context, write ? SCE_GXM_DEPTH_WRITE_ENABLED
                       : SCE_GXM_DEPTH_WRITE_DISABLED);
}

} // namespace

VitaRenderBackend::VitaRenderBackend() = default;

VitaRenderBackend::~VitaRenderBackend() { shutdown(); }

bool VitaRenderBackend::initialize() {
    if (ready_) {
        return true;
    }
    if (vita2d_init_advanced(3u * 1024u * 1024u) < 0) {
        return false;
    }
    ready_ = true;
    return true;
}

void VitaRenderBackend::release_textures() {
    for (TextureSlot& slot : texture_slots_) {
        if (slot.texture != nullptr) {
            vita2d_free_texture(static_cast<vita2d_texture*>(slot.texture));
        }
        slot = {};
    }
    if (overlay_texture_ != nullptr) {
        vita2d_free_texture(static_cast<vita2d_texture*>(overlay_texture_));
        overlay_texture_ = nullptr;
    }
    overlay_width_ = 0;
    overlay_height_ = 0;
}

void VitaRenderBackend::shutdown() {
    if (!ready_) {
        return;
    }
    if (drawing_) {
        vita2d_end_drawing();
        drawing_ = false;
    }
    release_textures();
    vita2d_fini();
    ready_ = false;
    frame_index_ = 0;
    uploaded_textures_ = 0;
}

bool VitaRenderBackend::begin_frame() {
    if (!ready_ || drawing_) {
        return false;
    }
    vita2d_start_drawing();
    set_depth_state(false, true);
    vita2d_clear_screen();
    set_depth_state(true, true);
    drawing_ = true;
    ++frame_index_;
    return true;
}

void VitaRenderBackend::end_frame() {
    if (!drawing_) {
        return;
    }
    vita2d_end_drawing();
    vita2d_swap_buffers();
    vita2d_wait_rendering_done();
    drawing_ = false;
}

void* VitaRenderBackend::texture_for(render::TextureView view) {
    if (view.pixels == nullptr || view.width == 0 || view.height == 0) {
        return nullptr;
    }
    TextureSlot* selected = nullptr;
    for (TextureSlot& slot : texture_slots_) {
        if (slot.texture != nullptr && slot.source == view.pixels &&
            slot.width == view.width && slot.height == view.height) {
            slot.last_used = frame_index_;
            return slot.texture;
        }
        if (slot.texture == nullptr && selected == nullptr) {
            selected = &slot;
        }
    }
    if (selected == nullptr) {
        selected = &texture_slots_[0];
        for (TextureSlot& slot : texture_slots_) {
            if (slot.last_used < selected->last_used) {
                selected = &slot;
            }
        }
        vita2d_free_texture(static_cast<vita2d_texture*>(selected->texture));
        *selected = {};
    }
    vita2d_texture* texture = vita2d_create_empty_texture(view.width,
                                                           view.height);
    if (texture == nullptr) {
        return nullptr;
    }
    // Match the sampler state used by the original Vita renderer: world
    // materials may cross tile seams and need linear filtering at speed.
    sceGxmTextureSetUAddrMode(&texture->gxm_tex, SCE_GXM_TEXTURE_ADDR_REPEAT);
    sceGxmTextureSetVAddrMode(&texture->gxm_tex, SCE_GXM_TEXTURE_ADDR_REPEAT);
    vita2d_texture_set_filters(texture, SCE_GXM_TEXTURE_FILTER_LINEAR,
                               SCE_GXM_TEXTURE_FILTER_LINEAR);
    auto* destination = static_cast<std::uint32_t*>(
        vita2d_texture_get_datap(texture));
    const unsigned stride = vita2d_texture_get_stride(texture) / sizeof(
        std::uint32_t);
    if (destination == nullptr || stride < view.width) {
        vita2d_free_texture(texture);
        return nullptr;
    }
    for (unsigned row = 0; row < view.height; ++row) {
        std::memcpy(destination + static_cast<std::size_t>(row) * stride,
                    view.pixels + static_cast<std::size_t>(row) * view.width,
                    static_cast<std::size_t>(view.width) * sizeof(
                        std::uint32_t));
    }
    selected->source = view.pixels;
    selected->width = view.width;
    selected->height = view.height;
    selected->texture = texture;
    selected->last_used = frame_index_;
    ++uploaded_textures_;
    return texture;
}

bool VitaRenderBackend::draw(const render::RenderPrimitive& primitive) {
    if (!drawing_) {
        return false;
    }
    if (void* texture = texture_for(primitive.texture)) {
        vita2d_texture_vertex vertices[3]{};
        for (unsigned index = 0; index < 3; ++index) {
            vertices[index] = make_textured_vertex(primitive.vertices[index]);
        }
        vita2d_draw_array_textured(
            static_cast<vita2d_texture*>(texture),
            SCE_GXM_PRIMITIVE_TRIANGLES, vertices, 3, primitive.color);
    } else {
        vita2d_color_vertex vertices[3]{};
        for (unsigned index = 0; index < 3; ++index) {
            vertices[index] = make_color_vertex(primitive.vertices[index],
                                                primitive.color);
        }
        vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, vertices, 3);
    }
    return true;
}

bool VitaRenderBackend::submit_one(void* context,
                                   const render::RenderPrimitive& primitive) {
    auto* backend = static_cast<VitaRenderBackend*>(context);
    return backend != nullptr && backend->draw(primitive);
}

void VitaRenderBackend::draw_overlay(const std::uint32_t* pixels,
                                     unsigned width, unsigned height,
                                     unsigned pitch) {
    if (!drawing_ || pixels == nullptr || width == 0 || height == 0 ||
        pitch < width) {
        return;
    }
    if (overlay_texture_ == nullptr || overlay_width_ != width ||
        overlay_height_ != height) {
        if (overlay_texture_ != nullptr) {
            vita2d_free_texture(
                static_cast<vita2d_texture*>(overlay_texture_));
        }
        overlay_texture_ = vita2d_create_empty_texture(width, height);
        overlay_width_ = width;
        overlay_height_ = height;
        if (overlay_texture_ != nullptr) {
            vita2d_texture_set_filters(
                static_cast<vita2d_texture*>(overlay_texture_),
                SCE_GXM_TEXTURE_FILTER_LINEAR,
                SCE_GXM_TEXTURE_FILTER_LINEAR);
        }
    }
    auto* texture = static_cast<vita2d_texture*>(overlay_texture_);
    if (texture == nullptr) {
        return;
    }
    auto* destination = static_cast<std::uint32_t*>(
        vita2d_texture_get_datap(texture));
    const unsigned stride = vita2d_texture_get_stride(texture) / sizeof(
        std::uint32_t);
    if (destination == nullptr || stride < width) {
        return;
    }
    for (unsigned row = 0; row < height; ++row) {
        std::memcpy(destination + static_cast<std::size_t>(row) * stride,
                    pixels + static_cast<std::size_t>(row) * pitch,
                    static_cast<std::size_t>(width) * sizeof(std::uint32_t));
    }
    const vita2d_texture_vertex vertices[6] = {
        {0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {static_cast<float>(width), 0.0f, 0.0f, 1.0f, 0.0f},
        {0.0f, static_cast<float>(height), 0.0f, 0.0f, 1.0f},
        {static_cast<float>(width), 0.0f, 0.0f, 1.0f, 0.0f},
        {static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f,
         1.0f},
        {0.0f, static_cast<float>(height), 0.0f, 0.0f, 1.0f},
    };
    set_depth_state(false, false);
    vita2d_draw_array_textured(texture, SCE_GXM_PRIMITIVE_TRIANGLES,
                               vertices, 6, 0xffffffffu);
    set_depth_state(true, true);
}

void VitaRenderBackend::submit_overlay(void* context,
                                       const std::uint32_t* pixels,
                                       unsigned width, unsigned height,
                                       unsigned pitch) {
    auto* backend = static_cast<VitaRenderBackend*>(context);
    if (backend != nullptr) {
        backend->draw_overlay(pixels, width, height, pitch);
    }
}

std::size_t VitaRenderBackend::submit_batch(
    void* context, const render::RenderPrimitive* primitives,
    std::size_t count) {
    auto* backend = static_cast<VitaRenderBackend*>(context);
    if (backend == nullptr || primitives == nullptr || count == 0 ||
        !backend->drawing_) {
        return 0;
    }
    const render::TextureView texture = primitives[0].texture;
    for (std::size_t index = 1; index < count; ++index) {
        if (!same_texture(texture, primitives[index].texture)) {
            std::size_t drawn = 0;
            for (std::size_t fallback = 0; fallback < count; ++fallback) {
                if (backend->draw(primitives[fallback])) {
                    ++drawn;
                }
            }
            return drawn;
        }
        // vita2d's textured vertex format carries one modulation color per
        // draw call. Preserve the portable renderer's per-primitive color by
        // falling back to individual draws when a sorted span changes it.
        if (texture.pixels != nullptr &&
            primitives[index].color != primitives[0].color) {
            std::size_t drawn = 0;
            for (std::size_t fallback = 0; fallback < count; ++fallback) {
                if (backend->draw(primitives[fallback])) {
                    ++drawn;
                }
            }
            return drawn;
        }
    }
    if (texture.pixels != nullptr && texture.width != 0 &&
        texture.height != 0) {
        void* gpu_texture = backend->texture_for(texture);
        if (gpu_texture == nullptr) {
            return 0;
        }
        for (std::size_t offset = 0; offset < count; offset += 64u) {
            const std::size_t submitted = std::min<std::size_t>(
                count - offset, 64u);
            vita2d_texture_vertex vertices[kBatchVertices]{};
            for (std::size_t index = 0; index < submitted; ++index) {
                for (unsigned vertex = 0; vertex < 3; ++vertex) {
                    vertices[index * 3u + vertex] = make_textured_vertex(
                        primitives[offset + index].vertices[vertex]);
                }
            }
            vita2d_draw_array_textured(
                static_cast<vita2d_texture*>(gpu_texture),
                SCE_GXM_PRIMITIVE_TRIANGLES, vertices,
                static_cast<unsigned>(submitted * 3u), primitives[offset].color);
        }
    } else {
        for (std::size_t offset = 0; offset < count; offset += 64u) {
            const std::size_t submitted = std::min<std::size_t>(
                count - offset, 64u);
            vita2d_color_vertex vertices[kBatchVertices]{};
            for (std::size_t index = 0; index < submitted; ++index) {
                for (unsigned vertex = 0; vertex < 3; ++vertex) {
                    vertices[index * 3u + vertex] = make_color_vertex(
                        primitives[offset + index].vertices[vertex],
                        primitives[offset + index].color);
                }
            }
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, vertices,
                              static_cast<unsigned>(submitted * 3u));
        }
    }
    return count;
}

render::RenderBackend VitaRenderBackend::backend() {
    return {&VitaRenderBackend::submit_one, this,
            &VitaRenderBackend::submit_batch,
            &VitaRenderBackend::submit_overlay};
}

} // namespace nfsmw::vita
