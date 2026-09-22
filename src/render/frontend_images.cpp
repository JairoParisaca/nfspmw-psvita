#include "nfsmw/render/frontend_renderer.hpp"
#include "nfsmw/platform/file.hpp"
#include <cmath>
#include <cstring>
#include <initializer_list>
namespace nfsmw::render {
FrontendRenderer::FngImageSource FrontendRenderer::frontend_fng_image_source(
    std::uint32_t resource_index,
    const nfsmw::assets::TpkTextureProbe& logo,
    const std::uint32_t* logo_pixels,
    const nfsmw::assets::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::assets::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local) {
    switch (resource_index) {
    case 2:
        return {&base_poly, base_poly_pixels_local};
    case 3:
        return {&base_stripe, base_stripe_pixels_local};
    case 15:
        return {&logo, logo_pixels};
    case 4: case 5: case 6: case 7: case 8: case 9: case 10: case 11:
    case 13: case 14: case 16: case 17: {
        // The frontend_asset_* arrays start at resource 4, but resource 12
        // is FONT_MW_TITLE and therefore is intentionally not in that array.
        unsigned asset_index = 0;
        switch (resource_index) {
        case 4: asset_index = 0; break;
        case 5: asset_index = 1; break;
        case 6: asset_index = 2; break;
        case 7: asset_index = 3; break;
        case 8: asset_index = 4; break;
        case 9: asset_index = 5; break;
        case 10: asset_index = 6; break;
        case 11: asset_index = 7; break;
        case 13: asset_index = 8; break;
        case 14: asset_index = 9; break;
        case 16: asset_index = 10; break;
        case 17: asset_index = 11; break;
        default: break;
        }
        return {&frontend_asset_probes[asset_index],
                frontend_asset_pixels[asset_index]};
    }
    default:
        return {};
    }
}


bool FrontendRenderer::draw_fng_image_object(
    const nfsmw::assets::FngUiSummary& fng,
    const nfsmw::assets::FngObject& object,
    const nfsmw::assets::TpkTextureProbe& logo,
    const std::uint32_t* logo_pixels,
    const nfsmw::assets::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::assets::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local) {
    if (object.type != 1 || object.resource_index == 0xffffffffu) {
        return false;
    }

    // Some FrontB image nodes carry no SAD position of their own: their
    // position and scale are inherited from a container (for example the
    // MW_Logo node is child of the x=448,y=59 alignment container). Resolve
    // that parent chain instead of replacing the FNG layout with a guessed
    // rectangle.
    float canvas_x = object.canvas_x;
    float canvas_y = object.canvas_y;
    float scale_x = object.scale_x > 0.01f ? object.scale_x : 1.0f;
    float scale_y = object.scale_y > 0.01f ? object.scale_y : 1.0f;
    bool have_anchor = object.has_world_position;
    std::uint32_t parent_id = object.parent_id;
    for (unsigned depth = 0; !have_anchor && depth < 8u; ++depth) {
        if (parent_id == 0u) {
            break;
        }
        const nfsmw::assets::FngObject* parent = nullptr;
        for (std::size_t candidate = 0; candidate < fng.object_count;
             ++candidate) {
            if (fng.objects[candidate].node_id == parent_id) {
                parent = &fng.objects[candidate];
                break;
            }
        }
        if (parent == nullptr) {
            break;
        }
        if (parent->has_world_position) {
            canvas_x = parent->canvas_x;
            canvas_y = parent->canvas_y;
            scale_x *= parent->scale_x > 0.01f ? parent->scale_x : 1.0f;
            scale_y *= parent->scale_y > 0.01f ? parent->scale_y : 1.0f;
            have_anchor = true;
        }
        parent_id = parent->parent_id;
    }
    if (!have_anchor) {
        return false;
    }
    const FngImageSource source = frontend_fng_image_source(
        object.resource_index, logo, logo_pixels, base_poly,
        base_poly_pixels_local, base_stripe, base_stripe_pixels_local);
    if (source.probe == nullptr || source.pixels == nullptr ||
        !source.probe->texture_ok || source.probe->width == 0 ||
        source.probe->height == 0) {
        return false;
    }

    unsigned target_width = static_cast<unsigned>(
        std::lround(static_cast<float>(source.probe->width) * scale_x));
    unsigned target_height = static_cast<unsigned>(
        std::lround(static_cast<float>(source.probe->height) * scale_y));
    if (target_width == 0 || target_height == 0) {
        return false;
    }

    // A SAD position belongs to the object anchor.  For image children in
    // demonstrate this), so use a signed centred rectangle.  This also
    // handles resources that are intentionally partially off-canvas.
    const int left = static_cast<int>(std::lround(canvas_x)) -
                     static_cast<int>(target_width / 2u);
    const int top = static_cast<int>(std::lround(canvas_y)) -
                    static_cast<int>(target_height / 2u);
    draw_texture_logical_signed(source.pixels, source.probe->width,
                                source.probe->height, left, top,
                                target_width, target_height);
    return true;
}


bool FrontendRenderer::draw_fng_main_menu_images(
    const nfsmw::assets::FngUiSummary& fng,
    const nfsmw::assets::TpkTextureProbe& logo,
    const std::uint32_t* logo_pixels,
    const nfsmw::assets::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::assets::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local) {
    bool drawn = false;
    // MainMenu.fng contains alternate screens and diagnostic/statistics
    // objects.  Draw only resources whose parsed FI candidate is visible.
    // MW_Logo is the exception: its image node has If=0 because the state
    // machine selects it through the parent container, so the original logo
    // is always emitted for the main composition.
    for (std::size_t index = 0; index < fng.object_count; ++index) {
        const nfsmw::assets::FngObject& object = fng.objects[index];
        // Resolve every drawable resource declared by MainMenu.fng. The
        // renderer must not invent a panel/icon when an original request is
        // absent; unresolved resources are simply skipped below.
        if (object.resource_index < 2u || object.resource_index > 17u ||
            object.resource_index == 12u) {
            continue;
        }
        if (object.resource_index != 15 && !object.visible_candidate) {
            continue;
        }
        if (draw_fng_image_object(fng, object, logo, logo_pixels,
                                   base_poly, base_poly_pixels_local,
                                   base_stripe, base_stripe_pixels_local)) {
            drawn = true;
        }
    }
    return drawn;
}


void FrontendRenderer::draw_frontend_panel(const nfsmw::assets::TpkTextureProbe& base_poly,
                         const std::uint32_t* base_poly_pixels_local,
                         unsigned left, unsigned top, unsigned width,
                         unsigned height, std::uint32_t fallback_color) {
    // BasePoly is an original FEng resource. If it is unavailable, draw
    // nothing; a synthetic rectangle would hide the real loading failure.
    (void)fallback_color;
    if (base_poly.texture_ok) {
        draw_texture_logical(base_poly_pixels_local, base_poly.width,
                             base_poly.height, left, top, width, height);
    }
}


void FrontendRenderer::draw_frontend_stripe(const nfsmw::assets::TpkTextureProbe& base_stripe,
                          const std::uint32_t* base_stripe_pixels_local,
                          unsigned left, unsigned top, unsigned width,
                          unsigned height, std::uint32_t fallback_color) {
    // BaseStripe carries the original frontend rule/highlight treatment.
    // Never replace it with a generated solid-color bar.
    (void)fallback_color;
    if (base_stripe.texture_ok) {
        draw_texture_logical(base_stripe_pixels_local, base_stripe.width,
                             base_stripe.height, left, top, width, height);
    }
}

}
