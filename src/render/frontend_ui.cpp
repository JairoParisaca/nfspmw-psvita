#include "nfsmw/render/frontend_renderer.hpp"
#include "nfsmw/platform/file.hpp"
#include <cmath>
#include <cstring>
#include <initializer_list>
namespace nfsmw::render {
bool FrontendRenderer::is_original_fng_metadata_label(const char* text) {
    if (text == nullptr || text[0] == '\0') {
        return true;
    }
    // These strings are names of receivers/debug objects stored in the
    // original FNG. They are useful in the probe, but are not visible UI
    // labels in the active FrontEnd state.
    constexpr const char* kMetadata[] = {
        "global sound", "LEAVE SCREEN", "LEAVE HANDLER", "Event Handler",
        "EVENT RESPONSES", "Option title", "little timmy", "Button 1",
        "Button 2", "Button 3", "Enter Name:", "Generic Message", "Donee",
    };
    for (const char* candidate : kMetadata) {
        if (std::strcmp(text, candidate) == 0) {
            return true;
        }
    }
    // MainMenu's statistics panel is another Scrp branch. It must not be
    // composited over the boot/main-menu branch merely because both branches
    // are present in the same original FNG container.
    return std::strstr(text, "Completion:") != nullptr ||
           std::strcmp(text, "Rap Sheet:") == 0 ||
           std::strcmp(text, "Challenge Series:") == 0 ||
           std::strcmp(text, "XX/XX") == 0 ||
           std::strcmp(text, "100%") == 0;
}


void FrontendRenderer::draw_original_fng_labels(const nfsmw::assets::FngUiSummary& fng,
                              FrontendScreen screen) {
    // This is deliberately a literal FEng pass: the string, transform and
    // visibility candidate all come from the extracted FNG object. It is a
    // useful first renderer for the original resource and does not invent a
    // replacement menu. Scrp/FI state selection will later narrow this pass
    // to the active branch instead of drawing all static label candidates.
    const std::uint32_t color = display_rgba(236, 236, 236, 255);
    for (std::size_t index = 0; index < fng.object_count; ++index) {
        const nfsmw::assets::FngObject& object = fng.objects[index];
        const bool active_visibility = object.has_state_visibility
            ? object.state_visibility_candidate : object.visible_candidate;
        if (object.type != 2u || !object.has_text ||
            object.text[0] == '\0' || !object.has_world_position ||
            !active_visibility ||
            is_original_fng_metadata_label(object.text)) {
            continue;
        }
        if (screen == FrontendScreen::MainMenu &&
            (std::strstr(object.text, "Completion:") != nullptr ||
             std::strcmp(object.text, "Rap Sheet:") == 0 ||
             std::strcmp(object.text, "Challenge Series:") == 0 ||
             std::strcmp(object.text, "XX/XX") == 0 ||
             std::strcmp(object.text, "100%") == 0)) {
            continue;
        }
        const int x = static_cast<int>(std::lround(object.canvas_x));
        const int y = static_cast<int>(std::lround(object.canvas_y));
        if (x < 0 || x >= static_cast<int>(kLogicalWidth) ||
            y < 0 || y >= static_cast<int>(kLogicalHeight)) {
            continue;
        }
        bool duplicate = false;
        for (std::size_t previous = 0; previous < index; ++previous) {
            const nfsmw::assets::FngObject& prior = fng.objects[previous];
            if (prior.type == 2u && prior.has_text &&
                std::strcmp(prior.text, object.text) == 0 &&
                prior.has_world_position &&
                (prior.has_state_visibility
                     ? prior.state_visibility_candidate
                     : prior.visible_candidate) &&
                std::abs(static_cast<int>(std::lround(prior.canvas_x)) - x) <=
                    8 &&
                std::abs(static_cast<int>(std::lround(prior.canvas_y)) - y) <=
                    8) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        draw_body_text(object.text, static_cast<unsigned>(x),
                       static_cast<unsigned>(y), 1u, color);
    }
}


void FrontendRenderer::draw_title_text(const char* text, unsigned left, unsigned top,
                     unsigned scale, std::uint32_t color) {
    if (active_title_font != nullptr && active_title_font_pixels != nullptr &&
        active_title_metrics != nullptr) {
        draw_font_text_logical(text, left, top, scale, color,
                               *active_title_font, active_title_font_pixels,
                               *active_title_metrics);
    }
}


const char* FrontendRenderer::frontend_screen_title(FrontendScreen screen) {
    switch (screen) {
    case FrontendScreen::ProfileManager:
        return "PROFILE";
    case FrontendScreen::Career:
        return "CAREER";
    case FrontendScreen::Garage:
        return "GARAGE";
    case FrontendScreen::QuickRace:
        return "QUICK RACE";
    case FrontendScreen::Options:
        return "OPTIONS";
    case FrontendScreen::MainMenu:
    default:
        return "MENU";
    }
}


bool FrontendRenderer::fng_has_text(const nfsmw::assets::FngUiSummary& fng, const char* text) {
    if (text == nullptr) {
        return false;
    }
    for (std::size_t i = 0; i < fng.object_count; ++i) {
        if (fng.objects[i].has_text &&
            std::strcmp(fng.objects[i].text, text) == 0) {
            return true;
        }
    }
    return false;
}


void FrontendRenderer::draw_pc_main_menu_overlay(
    const nfsmw::assets::MainMenuTextSet& texts, unsigned selected,
    const nfsmw::assets::TpkTextureProbe& base_poly,
    const std::uint32_t* base_poly_pixels_local,
    const nfsmw::assets::TpkTextureProbe& base_stripe,
    const std::uint32_t* base_stripe_pixels_local) {
#if 0
    // The PC frontend is a horizontal carousel over the 3D crib.  The old
    // implementation drew the console-style four-row card here, which made
    // an otherwise valid scene look unrelated to the PC game.  Keep this
    // layer in the 640x480 FEng canvas and let the final viewport conversion
    // handle Vita's 960x544 output.
    const std::uint32_t white = display_rgba(244, 244, 244, 255);
    const std::uint32_t muted = display_rgba(164, 164, 164, 255);
    const std::uint32_t orange = display_rgba(236, 151, 25, 255);
    const std::uint32_t panel = display_rgba(3, 5, 9, 225);
    const char* labels[] = {
        texts.career_ok ? texts.career : "CAREER",
        texts.quick_race_ok ? texts.quick_race : "QUICK PLAY",
        texts.options_ok ? texts.options : "OPTIONS",
        texts.exit_ok ? texts.exit : "EXIT",
    };

    // Original frontend splat/graffiti resources.  They sit over the crib
    // and under the navigation widgets in the PC composition.
    if (frontend_asset_probes[2].texture_ok) {
        draw_texture_logical_signed(frontend_asset_pixels[2],
                                    frontend_asset_probes[2].width,
                                    frontend_asset_probes[2].height,
                                    0, 340, 315, 140);
    }
    if (frontend_asset_probes[3].texture_ok) {
        draw_texture_logical_signed(frontend_asset_pixels[3],
                                    frontend_asset_probes[3].width,
                                    frontend_asset_probes[3].height,
                                    418, 335, 220, 130);
    }
    if (frontend_asset_probes[4].texture_ok) {
        draw_texture_logical_signed(frontend_asset_pixels[4],
                                    frontend_asset_probes[4].width,
                                    frontend_asset_probes[4].height,
                                    515, 365, 125, 100);
    }

    // Original frontend grime/splatter resource.  A solid fallback keeps the
    // layout readable when an older frontend pack omits it.
    if (frontend_asset_probes[5].texture_ok) {
        draw_texture_logical_signed(frontend_asset_pixels[5],
                                    frontend_asset_probes[5].width,
                                    frontend_asset_probes[5].height,
                                    306, 331, 334, 149);
    } else {
        fill_rect_logical(306, 331, 334, 149, panel);
    }

    // Music/track card at the lower-left of the PC layout.
    draw_frontend_panel(base_poly, base_poly_pixels_local,
                        28, 403, 274, 50, panel);
    draw_frontend_stripe(base_stripe, base_stripe_pixels_local,
                         28, 403, 274, 3, orange);
    draw_body_text("NINE THOU", 47, 414, 1, white);
    draw_body_text("STYLES OF BEYOND", 47, 433, 1, muted);
    draw_body_text("TRACK", 301, 418, 1, white);

    // Navigation arrows and four compact carousel slots.  The selected slot
    // uses the original Main_Icon_Car_Select artwork; the remaining slots
    // retain the same resource at reduced size until their individual FNG
    // icon requests are decoded.
    draw_title_text("<", 320, 397, 1, muted);
    draw_title_text(">", 580, 397, 1, orange);
    const unsigned slot_x[] = {375, 428, 481, 534};
    for (unsigned i = 0; i < 4; ++i) {
        const bool is_selected = selected == i;
        if (is_selected) {
            fill_rect_logical(slot_x[i] - 7, 382, 49, 4, orange);
            fill_rect_logical(slot_x[i] - 7, 432, 49, 4, orange);
        }
        if (frontend_asset_probes[8].texture_ok) {
            const unsigned size = is_selected ? 43u : 28u;
            const int left = static_cast<int>(slot_x[i]) -
                             static_cast<int>(size / 2u);
            const int top = is_selected ? 389 : 397;
            draw_texture_logical_signed(frontend_asset_pixels[8],
                                        frontend_asset_probes[8].width,
                                        frontend_asset_probes[8].height,
                                        left, top, size, size);
        }
    }
    // The carousel item labels are ordinary FEng body labels. Using
    // FONT_MW_TITLE here produced the oversized Gothic glyphs visible in the
    // previous screenshots; the original FNG uses the body atlas for these.
    draw_body_text(labels[selected < 4 ? selected : 0], 360, 443, 1, white);

    draw_body_text("A  ACCEPT", 33, 461, 1, white);
    draw_body_text("Y  GAME STATS", 145, 461, 1, white);
#endif
    (void)texts;
    (void)selected;
    (void)base_poly;
    (void)base_poly_pixels_local;
    (void)base_stripe;
    (void)base_stripe_pixels_local;
}


void FrontendRenderer::draw_fng_tree(const nfsmw::assets::FngUiSummary& fng,
                   const nfsmw::assets::MainMenuTextSet& texts,
                   const nfsmw::assets::LanguageCatalog& languages,
                   FrontendScreen screen,
                   unsigned selected, bool confirmed,
                   bool profile_created,
                   const nfsmw::assets::TpkTextureProbe& base_poly,
                   const std::uint32_t* base_poly_pixels_local,
                   const nfsmw::assets::TpkTextureProbe& base_stripe,
                   const std::uint32_t* base_stripe_pixels_local) {
    // Until the active FI/Ru state is resolved exactly, do not emit the
    // former hand-written profile/options screens. Their Spanish/English
    // strings and orange selection bars were not read from the active FNG.
    // The caller still renders original FNG image objects below.
    (void)screen;
    (void)selected;
    (void)confirmed;
    (void)profile_created;
    (void)fng;
    (void)texts;
    (void)languages;
    (void)base_poly;
    (void)base_poly_pixels_local;
    (void)base_stripe;
    (void)base_stripe_pixels_local;

    draw_original_fng_labels(fng, screen);
    return;

#if 0
    // MainMenu.fng contains several nested states (statistics, dialogs and
    // option screens), not only the four entries visible at boot. Rendering
    // every St object together was therefore incorrect: it mixed states and
    // produced labels such as "Challenge Series" on top of the boot menu.
    // Keep the parsed tree loaded, but render the verified boot state until
    // its message/hash state machine is mapped.
    if (screen != FrontendScreen::MainMenu) {
        const std::uint32_t panel = display_rgba(5, 7, 12, 255);
        const std::uint32_t text_color = display_rgba(236, 236, 236, 255);
        draw_frontend_panel(base_poly, base_poly_pixels_local,
                            167, 334, 307, 133, panel);
        if (screen == FrontendScreen::ProfileManager) {
            const char* profile_title = fng_has_text(fng, "profile manager")
                ? (std::strcmp(texts.language, "Spanish") == 0
                       ? "GESTOR DE PERFIL" : "PROFILE MANAGER")
                : "PERFIL";
            draw_body_text(profile_title, 207, 346, 1, text_color);
            draw_body_text(profile_created ? "PERFIL 1" : "SIN PERFIL",
                           220, 372, 1, text_color);
            const unsigned item_count = profile_created ? 2 : 1;
            const char* items[] = {
                profile_created
                    ? (std::strcmp(texts.language, "Spanish") == 0
                           ? "CONTINUAR" : "CONTINUE")
                    : (std::strcmp(texts.language, "Spanish") == 0
                           ? "CREAR PERFIL" : "CREATE PROFILE"),
                std::strcmp(texts.language, "Spanish") == 0
                    ? "BORRAR PERFIL" : "DELETE PROFILE"};
            for (unsigned i = 0; i < item_count; ++i) {
                const unsigned row_top = 397 + i * 23;
                const bool is_selected = selected == i;
                if (is_selected) {
                    fill_rect(logical_x(185), logical_y(row_top - 3),
                              logical_x(454) - logical_x(185),
                              logical_y(row_top + 19) - logical_y(row_top - 3),
                              display_rgba(238, 145, 42, 255));
                }
                draw_body_text(items[i], 197, row_top, 1,
                               is_selected ? display_rgba(18, 22, 30, 255)
                                           : text_color);
            }
            const bool spanish = std::strcmp(texts.language, "Spanish") == 0;
            const char* accept_label = fng_has_text(fng, "Accept")
                ? (spanish ? "ACEPTAR" : "ACCEPT") : "ACEPTAR";
            const char* back_label = fng_has_text(fng, "Back")
                ? (spanish ? "ATRAS" : "BACK") : "ATRAS";
            draw_body_text(accept_label, 197, 446, 1,
                           display_rgba(140, 180, 180, 255));
            draw_body_text(back_label, 370, 446, 1,
                           display_rgba(140, 180, 180, 255));
            (void)fng;
            (void)texts;
            return;
        }
        if (screen == FrontendScreen::Options) {
            const unsigned visible_rows = 5;
            const unsigned count = languages.count;
            unsigned first = 0;
            if (count > visible_rows && selected >= visible_rows) {
                first = selected - visible_rows + 1;
            }
            draw_frontend_panel(base_poly, base_poly_pixels_local,
                                167, 334, 307, 136, panel);
            draw_body_text("IDIOMA", 207, 346, 1, text_color);
            for (unsigned row = 0; row < visible_rows && first + row < count;
                 ++row) {
                const unsigned option_index = first + row;
                const unsigned row_top = 371 + row * 21;
                const bool is_selected = selected == option_index;
                if (is_selected) {
                    fill_rect(logical_x(185), logical_y(row_top - 3),
                              logical_x(454) - logical_x(185),
                              logical_y(row_top + 18) - logical_y(row_top - 3),
                              display_rgba(238, 145, 42, 255));
                }
                draw_body_text(languages.options[option_index].display_name,
                               197, row_top, 1,
                               is_selected ? display_rgba(18, 22, 30, 255)
                                           : text_color);
            }
            if (count == 0) {
                draw_body_text("SIN IDIOMAS", 197, 382, 1, text_color);
            }
            (void)fng;
            (void)texts;
            return;
        }
        // Do not paint diagnostic labels over an original FNG. Until the
        // receiver/state table is complete, leave the real screen content
        // clean instead of presenting "ORIGINAL FNG LOADED" as if it were a
        // game label.
        (void)frontend_screen_title(screen);
        (void)fng;
        (void)texts;
        (void)selected;
        (void)confirmed;
        return;
    }

    // The provisional PC overlay (hard-coded track card, arrows, repeated
    // car icon and labels) is deliberately disabled. MainMenu.fng image
    // objects were already rendered by draw_scene_screen; until the exact
    // MsgR/FI state is mapped, do not draw a non-original approximation.
    (void)fng;
    (void)texts;
    (void)languages;
    (void)selected;
    (void)confirmed;
    (void)base_poly;
    (void)base_poly_pixels_local;
    (void)base_stripe;
    (void)base_stripe_pixels_local;
#endif
}

}
