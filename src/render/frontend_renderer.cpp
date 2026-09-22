#include "nfsmw/render/frontend_renderer.hpp"
#include "nfsmw/platform/file.hpp"
#include <cmath>
#include <cstring>
#include <initializer_list>
namespace nfsmw::render {
void FrontendRenderer::draw_scene_screen(bool active, bool bun_ok, bool frontend_ok,
                       unsigned selected, bool confirmed,
                       const nfsmw::assets::TpkTextureProbe& logo,
                       const std::uint32_t* logo_pixels,
                       const nfsmw::assets::TpkTextureProbe& ea,
                       const std::uint32_t* ea_pixels_local,
                       const nfsmw::assets::TpkTextureProbe& base_poly,
                       const std::uint32_t* base_poly_pixels_local,
                       const nfsmw::assets::TpkTextureProbe& base_stripe,
                       const std::uint32_t* base_stripe_pixels_local,
                       const nfsmw::assets::FngUiSummary& fng,
                       const nfsmw::assets::MainMenuTextSet& texts,
                       const nfsmw::assets::LanguageCatalog& languages,
                       FrontendScreen screen, bool profile_created) {
    (void)active;
    (void)bun_ok;
    (void)frontend_ok;
    (void)ea;
    (void)ea_pixels_local;
    const bool show_crib_scene = screen == FrontendScreen::MainMenu ||
                                 screen == FrontendScreen::PressStart;
    const bool show_world_scene = show_crib_scene ||
                                  screen == FrontendScreen::Career ||
                                  screen == FrontendScreen::Garage ||
                                  screen == FrontendScreen::QuickRace;
    const std::uint32_t background = display_rgba(17, 25, 36, 255);

    for (unsigned y = 0; y < kScreenHeight; ++y) {
        for (unsigned x = 0; x < kScreenWidth; ++x) {
            framebuffer[y * kScreenPitch + x] = background;
        }
    }
    // The PC frontend is a 3D crib scene, not a flat logo-and-menu card. The
    // Stream the original crib platform and BMW M3 GTR E46 geometry behind
    // the FEng panels. The scene uses bounded software passes for Vita3K;
    // the source meshes are original game assets, not hand-drawn substitutes.
    const bool use_crib_scene_layer = screen == FrontendScreen::MainMenu ||
                                      screen == FrontendScreen::PressStart;
    const bool restore_crib_scene_layer = use_crib_scene_layer &&
                                          crib_scene_layer_ready;
    if (restore_crib_scene_layer) {
        std::memcpy(framebuffer, crib_scene_pixels, sizeof(framebuffer));
    } else if (show_world_scene) {
        if (screen == FrontendScreen::QuickRace) {
            draw_menu_world("FRONTEND/PLATFORMS/CAR_LOT.BIN", "SKY",
                            "CONCRETEFLOOR");
            // Car_Select is still a frontend screen, but the original menu
            // places the selected vehicle in front of the lot. Reuse the
            // generic vehicle scene pass here; the asset path is the only
            // vehicle-specific input, not the renderer.
            draw_menu_car();
        } else if (screen == FrontendScreen::Career ||
                   screen == FrontendScreen::Garage) {
            draw_menu_world("FRONTEND/PLATFORMS/CAREER_SAFEHOUSE.BIN",
                            "CRIB1_OBJECTS", "floor");
        } else {
            draw_menu_platform();
            draw_menu_car();
        }
        if (use_crib_scene_layer) {
            std::memcpy(crib_scene_pixels, framebuffer, sizeof(framebuffer));
            crib_scene_layer_ready = true;
        }
    }

    // Draw only image nodes and inherited positions from the active original
    // FNG. There is intentionally no guessed logo rectangle or diagnostic
    // header when FrontB/FNG is unavailable.
    // MainMenu.fng owns the main composition's image-resource table. Other
    // FNGs have different resource indices; feeding them through this
    // MainMenu-only resolver made MW_Logo repeat across Car_Select/Options.
    // Their text and 3D scene remain driven by their own original FNG data.
    if (fng.read_ok && std::strcmp(fng.fng_name, "MainMenu.fng") == 0) {
        (void)draw_fng_main_menu_images(
            fng, logo, logo_pixels, base_poly, base_poly_pixels_local,
            base_stripe, base_stripe_pixels_local);
    }

    if (screen == FrontendScreen::Bootup) {
        return;
    }
    if (screen == FrontendScreen::PressStart) {
        return;
    }

    if (fng.read_ok) {
        draw_fng_tree(fng, texts, languages, screen, selected, confirmed,
                      profile_created, base_poly, base_poly_pixels_local,
                      base_stripe, base_stripe_pixels_local);
    }
}


void FrontendRenderer::initialize(const char* globala_path, const char* globalb_path,
    const nfsmw::assets::LanguageCatalog& language_catalog) {
    const bool globala_found = globala_path != nullptr;
    const bool globalb_found = globalb_path != nullptr;
    logo = {};
    if (globala_found) {
        logo = nfsmw::assets::read_global_texture_named(
            globala_path, "MW_LOGO", mw_logo_pixels,
            sizeof(mw_logo_pixels) / sizeof(mw_logo_pixels[0]));
        if (!logo.texture_ok) {
            // Older language/region builds may not expose a stable TPK name;
            // retain the verified first-record fallback for those editions.
            logo = nfsmw::assets::read_global_texture(
                globala_path, 0, 0, mw_logo_pixels,
                sizeof(mw_logo_pixels) / sizeof(mw_logo_pixels[0]));
        }
    }
    // MainMenu.fng references its own MW_Logo.tga. Prefer that frontend
    // resource when available; GLOBAL remains the boot-layout fallback.
    nfsmw::assets::TpkTextureProbe frontend_logo =
        nfsmw::assets::read_frontend_texture(
            "MW_Logo.tga", frontend_logo_pixels,
            sizeof(frontend_logo_pixels) / sizeof(frontend_logo_pixels[0]));
    if (!frontend_logo.texture_ok) {
        frontend_logo = nfsmw::assets::read_frontend_texture(
            "MW_Logo", frontend_logo_pixels,
            sizeof(frontend_logo_pixels) / sizeof(frontend_logo_pixels[0]));
    }
    active_logo_pixels = mw_logo_pixels;
    if (frontend_logo.texture_ok) {
        logo = frontend_logo;
        active_logo_pixels = frontend_logo_pixels;
    }
    // MainMenu.fng uses these two shared primitives for its black panels and
    // green rules. Try the resource names emitted by the FNG first and the
    // extension form second; both naming conventions occur in clean PC data.
    base_poly =
        nfsmw::assets::read_frontend_texture(
            "BasePoly", base_poly_pixels,
            sizeof(base_poly_pixels) / sizeof(base_poly_pixels[0]));
    if (!base_poly.texture_ok) {
        base_poly = nfsmw::assets::read_frontend_texture(
            "BasePoly.tga", base_poly_pixels,
            sizeof(base_poly_pixels) / sizeof(base_poly_pixels[0]));
    }
    // BasePoly is stored in the original GlobalMessageTextures.tpk
    // (GLOBALA record 4 in this edition), not in FrontB.lzc. Resolve the
    // original TPK name first so record order can vary by release, then keep
    // the known index as a compatibility fallback.
    if (!base_poly.texture_ok && globala_found) {
        base_poly = nfsmw::assets::read_global_texture_named(
            globala_path, "BASEPOLY", base_poly_pixels,
            sizeof(base_poly_pixels) / sizeof(base_poly_pixels[0]));
        if (!base_poly.texture_ok) {
            base_poly = nfsmw::assets::read_global_texture(
                globala_path, 0, 4, base_poly_pixels,
                sizeof(base_poly_pixels) / sizeof(base_poly_pixels[0]));
        }
    }
    base_stripe =
        nfsmw::assets::read_frontend_texture(
            "BaseStripe", base_stripe_pixels,
            sizeof(base_stripe_pixels) / sizeof(base_stripe_pixels[0]));
    if (!base_stripe.texture_ok) {
        base_stripe = nfsmw::assets::read_frontend_texture(
            "BaseStripe.tga", base_stripe_pixels,
            sizeof(base_stripe_pixels) / sizeof(base_stripe_pixels[0]));
    }
    // BaseStripe belongs to GlobalTextures.tpk in GLOBALB (record 27).
    if (!base_stripe.texture_ok && globalb_found) {
        base_stripe = nfsmw::assets::read_global_texture_named(
            globalb_path, "BASESTRIPE", base_stripe_pixels,
            sizeof(base_stripe_pixels) / sizeof(base_stripe_pixels[0]));
        if (!base_stripe.texture_ok) {
            base_stripe = nfsmw::assets::read_global_texture(
                globalb_path, 0, 27, base_stripe_pixels,
                sizeof(base_stripe_pixels) / sizeof(base_stripe_pixels[0]));
        }
    }
    // FrontB's decorative assets are part of the original MainMenu tree.
    // Decode them once during startup; the renderer can then place them from
    // the FNG resource-request indices without repeatedly walking FrontB.
    for (unsigned asset = 0; asset < kFrontendAssetCount; ++asset) {
        frontend_asset_probes[asset] = nfsmw::assets::read_frontend_texture(
            kFrontendAssetNames[asset], frontend_asset_pixels[asset],
            kFrontendAssetPixelCapacity);
    }
    // The Xbox-style crib is stored beside the platform geometry. Its
    // console TPK uses records with the original texture names and DXT1/DXT3
    // payloads; prefer the industrial atlas used by the garage scene and
    // retain FLOOR1 as a real-resource fallback for incomplete releases.
    platform_texture = nfsmw::assets::read_platform_texture(
        "INDUSTRIAL_SCENE", platform_texture_pixels,
        sizeof(platform_texture_pixels) / sizeof(platform_texture_pixels[0]));
    platform_floor_texture = nfsmw::assets::read_platform_texture(
        "FLOOR1", platform_floor_pixels,
        sizeof(platform_floor_pixels) / sizeof(platform_floor_pixels[0]));
    load_menu_car_texture();
    ea = {};
    if (globalb_found) {
        ea = nfsmw::assets::read_global_texture(
            globalb_path, 0, 0, ea_pixels,
            sizeof(ea_pixels) / sizeof(ea_pixels[0]));
    }
    font_body = {};
    if (globala_found) {
        font_body = nfsmw::assets::read_global_texture_named(
            globala_path, "FONT_MW_BODY", font_body_pixels,
            sizeof(font_body_pixels) / sizeof(font_body_pixels[0]));
        if (!font_body.texture_ok) {
            font_body = nfsmw::assets::read_global_texture(
                globala_path, 0, 2, font_body_pixels,
                sizeof(font_body_pixels) / sizeof(font_body_pixels[0]));
        }
    }
    font_title =
        nfsmw::assets::read_frontend_texture(
            "FONT_MW_TITLE", font_title_pixels,
            sizeof(font_title_pixels) / sizeof(font_title_pixels[0]));
    const auto log_original_texture =
        [](const char* name, const nfsmw::assets::TpkTextureProbe& probe) {
            nfsmw::platform::log(
                "[NFS-ORIGINAL] texture=%s read=%u metadata=%u decoded=%u "
                "index=%u size=%u dims=%ux%u compression=0x%08x\\n",
                name != nullptr ? name : "(null)",
                probe.read_ok ? 1u : 0u, probe.metadata_ok ? 1u : 0u,
                probe.texture_ok ? 1u : 0u, probe.texture_index,
                probe.image_size, probe.width, probe.height, probe.compression);
        };
    log_original_texture("MW_Logo", logo);
    log_original_texture("BasePoly", base_poly);
    log_original_texture("BaseStripe", base_stripe);
    log_original_texture("PlatformCrib/INDUSTRIAL_SCENE", platform_texture);
    log_original_texture("PlatformCrib/FLOOR1", platform_floor_texture);
    log_original_texture("BMW/TEXTURES", car_texture);
    log_original_texture("GlobalB/EA", ea);
    log_original_texture("FONT_MW_BODY", font_body);
    log_original_texture("FONT_MW_TITLE", font_title);
    char language_font_path[128]{};
    bool language_font_found = false;
    if (language_catalog.read_ok &&
        language_catalog.selected < language_catalog.count) {
        language_font_found = nfsmw::assets::resolve_data_path(
            language_catalog.options[language_catalog.selected].relative_path,
            language_font_path, sizeof(language_font_path));
    }
    if (!language_font_found) {
        language_font_found = nfsmw::assets::resolve_data_path(
            "LANGUAGES/English.bin", language_font_path,
            sizeof(language_font_path));
    }
    body_metrics = {};
    if (globala_found) {
        body_metrics = nfsmw::assets::read_font_metrics(
            globala_path, "font_mw_body");
    }
    title_metrics = {};
    if (language_font_found) {
        title_metrics = nfsmw::assets::read_font_metrics(
            language_font_path, "font_mw_title");
    }
    active_body_font = &font_body;
    active_title_font = &font_title;
    active_body_metrics = &body_metrics;
    active_title_metrics = &title_metrics;
    active_body_font_pixels = font_body_pixels;
    active_title_font_pixels = font_title_pixels;

}


bool FrontendRenderer::refresh_language_fonts(const nfsmw::assets::LanguageCatalog& languages) {
    title_metrics = nfsmw::assets::FontMetricsProbe{};
    if (!languages.read_ok || languages.selected >= languages.count) {
        return false;
    }
    char path[128]{};
    if (!nfsmw::assets::resolve_data_path(
            languages.options[languages.selected].relative_path,
            path, sizeof(path))) {
        return false;
    }
    title_metrics = nfsmw::assets::read_font_metrics(path, "font_mw_title");
    return title_metrics.read_ok;
}


void FrontendRenderer::draw(const nfsmw::assets::FngUiSummary& fng,
    const nfsmw::assets::MainMenuTextSet& texts,
    const nfsmw::assets::LanguageCatalog& languages, FrontendScreen screen,
    unsigned selected, bool confirmed, bool profile_created) {
    draw_scene_screen(false, false, false, selected, confirmed, logo,
        active_logo_pixels, ea, ea_pixels, base_poly, base_poly_pixels,
        base_stripe, base_stripe_pixels, fng, texts, languages, screen, profile_created);
}
void FrontendRenderer::video(const std::uint32_t* pixels, unsigned width, unsigned height) {
    draw_video_frame(pixels, width, height);
}

}
