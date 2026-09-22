#include "nfsmw/app/application.hpp"
#include "nfsmw/app/drive_screen.hpp"
#include "nfsmw/render/frontend_renderer.hpp"
#include "nfsmw/vita_video.hpp"
#ifdef NFSMW_VITA_GPU
#include "nfsmw/platform/vita_render_backend.hpp"
#endif
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/audioout.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <cstring>
namespace nfsmw::app {
namespace {
using frontend::FrontendScreen;
constexpr unsigned kScreenWidth=960, kScreenHeight=544, kScreenPitch=960;
constexpr unsigned kVideoWidth=480, kVideoHeight=240;
constexpr int kAudioBufferFrames=1024;
alignas(256) std::uint32_t video_pixels[kVideoWidth*kVideoHeight];
bool execute_frontend_callback(const nfsmw::assets::FrontendDispatch& dispatch,
                               nfsmw::assets::FngUiSummary& active_fng,
                               FrontendScreen& screen) {
    if (!dispatch.callback_found) {
        return false;
    }
    switch (dispatch.action) {
    case nfsmw::assets::FrontendAction::OpenCareer:
        active_fng = nfsmw::assets::read_frontend_fng(dispatch.target_fng);
        screen = FrontendScreen::ProfileManager;
        return active_fng.read_ok;
    case nfsmw::assets::FrontendAction::OpenQuickRace:
        active_fng = nfsmw::assets::read_frontend_fng(dispatch.target_fng);
        screen = FrontendScreen::QuickRace;
        return active_fng.read_ok;
    case nfsmw::assets::FrontendAction::OpenOptions:
        active_fng = nfsmw::assets::read_frontend_fng(dispatch.target_fng);
        screen = FrontendScreen::Options;
        return active_fng.read_ok;
    case nfsmw::assets::FrontendAction::OpenGarage:
        active_fng = nfsmw::assets::read_frontend_fng(dispatch.target_fng);
        screen = FrontendScreen::Garage;
        return active_fng.read_ok;
    case nfsmw::assets::FrontendAction::Exit:
        return true;
    case nfsmw::assets::FrontendAction::None:
    case nfsmw::assets::FrontendAction::BackToMainMenu:
    default:
        return false;
    }
}
}
int run() {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    const int audio_port = sceAudioOutOpenPort(
        SCE_AUDIO_OUT_PORT_TYPE_MAIN, kAudioBufferFrames, 48000,
        SCE_AUDIO_OUT_MODE_STEREO);
    alignas(64) std::int16_t audio_buffer[kAudioBufferFrames * 2]{};

    // Large game data is installed manually at ux0:/data/nfsmw/. The
    // resolver falls back to app0:/data/ so the small VPK smoke test remains
    // useful during development.
    char globala_path[128]{};
    char globalb_path[128]{};
    const bool globala_found = nfsmw::assets::resolve_data_path(
        "GLOBAL/GLOBALA.BUN", globala_path, sizeof(globala_path));
    const bool globalb_found = nfsmw::assets::resolve_data_path(
        "GLOBAL/GLOBALB.BUN", globalb_path, sizeof(globalb_path));
    const bool loading_layout_found = globala_found &&
        nfsmw::assets::contains_ascii_resource(globala_path, "loading_boot.fng");
    static const nfsmw::assets::FngUiSummary bootup_fng =
        nfsmw::assets::read_frontend_fng("MC_Bootup.fng");
    static const nfsmw::assets::FngUiSummary press_start_fng =
        nfsmw::assets::read_frontend_fng("PressStart.fng");
    static const nfsmw::assets::FngUiSummary profile_manager_fng =
        nfsmw::assets::read_frontend_fng("MC_ProfileManager.fng");
    static const nfsmw::assets::FngUiSummary main_menu =
        nfsmw::assets::read_main_menu_fng();
    const nfsmw::assets::FngUiSummary* layout_summaries[] = {
        &bootup_fng, &press_start_fng, &profile_manager_fng, &main_menu};
    // This file is deliberately external to the VPK. It gives the next
    // reverse-engineering pass a reproducible map of the original FEng
    // states as parsed on the target, including offsets and canvas positions.
    nfsmw::assets::write_frontend_layout_map(
        layout_summaries, sizeof(layout_summaries) / sizeof(layout_summaries[0]),
        "ux0:/data/nfsmw/frontend_layout_map.txt");
    nfsmw::assets::LanguageCatalog language_catalog =
        nfsmw::assets::read_language_catalog();
    nfsmw::assets::MainMenuTextSet menu_texts =
        nfsmw::assets::read_main_menu_texts();

    static nfsmw::render::FrontendRenderer renderer;
    renderer.initialize(globala_found ? globala_path : nullptr,
                        globalb_found ? globalb_path : nullptr, language_catalog);
    nfsmw::app::DriveScreen drive_screen(
        renderer.pixels(), kScreenWidth, kScreenHeight, kScreenPitch);
#ifdef NFSMW_VITA_GPU
    nfsmw::vita::VitaRenderBackend vita_backend;
#endif
    sceClibPrintf(
        "[NFS-ORIGINAL] FNG boot=%u press_start=%u profile=%u main_menu=%u "
        "main_objects=%u main_images=%u main_states=%u\\n",
        bootup_fng.read_ok ? 1u : 0u, press_start_fng.read_ok ? 1u : 0u,
        profile_manager_fng.read_ok ? 1u : 0u, main_menu.read_ok ? 1u : 0u,
        main_menu.object_count, main_menu.image_count, main_menu.state_count);
    // The selected language controls localized movie names too. The clean
    // release has English VP6 movies only; packaging copies the available
    // VP60 AVI files and this player falls back to English when a localized
    // movie is absent. The original PC frontend has three relevant
    // movie assets: EA logo, PSA, and the idle attract movie.
    nfsmw::vita::VitaVideo ealogo_video;
    nfsmw::vita::VitaVideo psa_video;
    nfsmw::vita::VitaVideo attract_movie_video;
    nfsmw::vita::VitaVideo* current_video = nullptr;
    unsigned movie_stage = 0;
    FrontendScreen movie_return_screen = FrontendScreen::PressStart;
    unsigned movie_return_selected = 0;
    auto open_movie_stage = [&](unsigned stage) {
        ealogo_video.close();
        psa_video.close();
        attract_movie_video.close();
        current_video = nullptr;
        bool opened = false;
        if (stage == 0) {
            opened = ealogo_video.open_movie("ealogo", menu_texts.language);
        } else if (stage == 1) {
            opened = psa_video.open_movie("psa", menu_texts.language);
        } else if (stage == 2) {
            opened = attract_movie_video.open_movie(
                "attract_movie", menu_texts.language);
        }
        if (opened) {
            movie_stage = stage;
            current_video = stage == 0
                ? &ealogo_video
                : stage == 1 ? &psa_video : &attract_movie_video;
        }
        return opened;
    };
    bool video_frame_ready = false;
    if (open_movie_stage(0) || open_movie_stage(1)) {
        video_frame_ready = current_video->decode_next(
            video_pixels, sizeof(video_pixels) / sizeof(video_pixels[0]),
            kVideoWidth, kVideoHeight);
    }

    auto pump_audio = [&]() {
        if (audio_port < 0 || current_video == nullptr ||
            !current_video->is_open() || !current_video->has_audio()) {
            return;
        }
        const int remaining = sceAudioOutGetRestSample(audio_port);
        if (remaining >= kAudioBufferFrames) {
            return;
        }
        std::size_t frames = 0;
        if (!current_video->take_audio(audio_buffer, kAudioBufferFrames,
                                       frames)) {
            return;
        }
        if (frames < kAudioBufferFrames) {
            std::memset(audio_buffer + frames * 2u, 0,
                        (kAudioBufferFrames - frames) * 2u *
                            sizeof(audio_buffer[0]));
        }
        sceAudioOutOutput(audio_port, audio_buffer);
    };
    pump_audio();

    unsigned selected = 0;
    bool confirmed = false;
    bool profile_created = false;
    std::uint32_t boot_frames = 0;
    std::uint32_t idle_frames = 0;
    FrontendScreen screen = FrontendScreen::Bootup;
    nfsmw::assets::FngUiSummary active_fng = bootup_fng;
    bool drive_active = false;
    if (screen == FrontendScreen::Bootup && video_frame_ready) {
        renderer.video(video_pixels, kVideoWidth, kVideoHeight);
    } else {
        renderer.draw(active_fng, menu_texts, language_catalog, screen, selected, confirmed, profile_created);
    }

    SceDisplayFrameBuf frame_buffer{};
    frame_buffer.size = sizeof(frame_buffer);
    frame_buffer.base = renderer.pixels();
    frame_buffer.pitch = kScreenPitch;
    frame_buffer.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    frame_buffer.width = kScreenWidth;
    frame_buffer.height = kScreenHeight;
    sceDisplaySetFrameBuf(&frame_buffer, SCE_DISPLAY_SETBUF_NEXTFRAME);

    std::uint32_t previous_buttons = 0;
    std::uint64_t video_frame_accumulator = 0;
    while (true) {
        SceCtrlData pad{};
        sceCtrlPeekBufferPositive(0, &pad, 1);

        const bool start_pressed =
            (pad.buttons & SCE_CTRL_START) != 0 &&
            (previous_buttons & SCE_CTRL_START) == 0;
        const bool cross_pressed =
            (pad.buttons & SCE_CTRL_CROSS) != 0 &&
            (previous_buttons & SCE_CTRL_CROSS) == 0;
        const bool up_pressed =
            (pad.buttons & SCE_CTRL_UP) != 0 &&
            (previous_buttons & SCE_CTRL_UP) == 0;
        const bool down_pressed =
            (pad.buttons & SCE_CTRL_DOWN) != 0 &&
            (previous_buttons & SCE_CTRL_DOWN) == 0;
        const bool left_pressed =
            (pad.buttons & SCE_CTRL_LEFT) != 0 &&
            (previous_buttons & SCE_CTRL_LEFT) == 0;
        const bool right_pressed =
            (pad.buttons & SCE_CTRL_RIGHT) != 0 &&
            (previous_buttons & SCE_CTRL_RIGHT) == 0;
        const bool circle_pressed =
            (pad.buttons & SCE_CTRL_CIRCLE) != 0 &&
            (previous_buttons & SCE_CTRL_CIRCLE) == 0;
        bool redraw = false;

        // Quick Race owns a separate runtime screen. It reuses the frontend
        // framebuffer but has its own bounded world/texture pools, fixed-step
        // vehicle simulation and camera. This keeps the original FNG flow
        // intact while making the exported PC world reachable from the Vita
        // application rather than only from host smoke tests.
        if (drive_active) {
            if (circle_pressed || start_pressed) {
                drive_screen.close();
#ifdef NFSMW_VITA_GPU
                vita_backend.shutdown();
                sceDisplaySetFrameBuf(&frame_buffer,
                                      SCE_DISPLAY_SETBUF_NEXTFRAME);
#endif
                drive_active = false;
                screen = FrontendScreen::MainMenu;
                active_fng = main_menu;
                selected = 1;
                confirmed = false;
                redraw = true;
            } else {
                nfsmw::drive::VehicleInput input{};
                input.throttle = (pad.buttons & SCE_CTRL_CROSS) != 0
                    ? 1.0f : 0.0f;
                input.brake = (pad.buttons & SCE_CTRL_SQUARE) != 0
                    ? 1.0f : 0.0f;
                input.steering = (static_cast<float>(pad.lx) - 128.0f) /
                    127.0f;
                input.nitro = (pad.buttons & SCE_CTRL_TRIANGLE) != 0;
                drive_screen.update(input, 1.0f / 60.0f);
#ifdef NFSMW_VITA_GPU
                if (vita_backend.ready() && vita_backend.begin_frame()) {
                    drive_screen.render(vita_backend.backend());
                    vita_backend.end_frame();
                } else {
                    drive_screen.render();
                }
#else
                drive_screen.render();
#endif
                previous_buttons = pad.buttons;
                sceDisplayWaitVblankStart();
                continue;
            }
        }

        // The Vita display loop runs at 60 Hz. Decode according to the
        // container's average frame rate instead of advancing one VP6 frame
        // on every vblank; otherwise a 30 fps EA logo would play twice as
        // fast. One frame is decoded at a time and copied into the display
        // buffer, keeping memory bounded.
        if (screen == FrontendScreen::Bootup && current_video != nullptr &&
            current_video->is_open()) {
            const nfsmw::vita::VideoInfo& video_info = current_video->info();
            const std::uint64_t frame_rate_den =
                video_info.frame_rate_den == 0 ? 1u : video_info.frame_rate_den;
            const std::uint64_t frame_threshold = 60u * frame_rate_den;
            video_frame_accumulator += video_info.frame_rate_num == 0
                ? 30u
                : video_info.frame_rate_num;
            if (video_frame_accumulator >= frame_threshold) {
                video_frame_accumulator -= frame_threshold;
                if (current_video->decode_next(
                        video_pixels,
                        sizeof(video_pixels) / sizeof(video_pixels[0]),
                        kVideoWidth, kVideoHeight)) {
                    video_frame_ready = true;
                    redraw = true;
                } else {
                    current_video->close();
                    video_frame_ready = false;
                    if (movie_stage == 0 && open_movie_stage(1)) {
                        video_frame_ready = current_video->decode_next(
                            video_pixels,
                            sizeof(video_pixels) / sizeof(video_pixels[0]),
                            kVideoWidth, kVideoHeight);
                    } else {
                        current_video = nullptr;
                    if (movie_stage == 2) {
                        screen = movie_return_screen;
                        active_fng = screen == FrontendScreen::MainMenu
                            ? main_menu : press_start_fng;
                        selected = movie_return_selected;
                    } else {
                        screen = FrontendScreen::PressStart;
                        active_fng = press_start_fng;
                        selected = 0;
                    }
                    confirmed = false;
                    }
                    video_frame_accumulator = 0;
                    redraw = true;
                }
            }
        }
        pump_audio();

        if (screen == FrontendScreen::Bootup) {
            ++boot_frames;
            if ((current_video != nullptr && current_video->is_open() &&
                 (start_pressed || cross_pressed)) ||
                (current_video == nullptr &&
                 (boot_frames >= 120 || start_pressed || cross_pressed))) {
                ealogo_video.close();
                psa_video.close();
                attract_movie_video.close();
                current_video = nullptr;
                video_frame_ready = false;
                if (movie_stage == 2) {
                    screen = movie_return_screen;
                    active_fng = screen == FrontendScreen::MainMenu
                        ? main_menu : press_start_fng;
                    selected = movie_return_selected;
                } else {
                    screen = FrontendScreen::PressStart;
                    active_fng = press_start_fng;
                    selected = 0;
                }
                confirmed = false;
                redraw = true;
            }
        } else if (screen == FrontendScreen::PressStart) {
            if (start_pressed || cross_pressed) {
                screen = FrontendScreen::ProfileManager;
                active_fng = profile_manager_fng;
                selected = 0;
                confirmed = false;
                redraw = true;
            }
        } else if (screen == FrontendScreen::ProfileManager) {
            const unsigned profile_items = profile_created ? 2 : 1;
            if (up_pressed) {
                selected = selected == 0 ? profile_items - 1 : selected - 1;
                confirmed = false;
                redraw = true;
            }
            if (down_pressed) {
                selected = (selected + 1) % profile_items;
                confirmed = false;
                redraw = true;
            }
            if (circle_pressed) {
                screen = FrontendScreen::PressStart;
                active_fng = press_start_fng;
                selected = 0;
                confirmed = false;
                redraw = true;
            }
            if (cross_pressed) {
                if (selected == 0) {
                    profile_created = true;
                    screen = FrontendScreen::MainMenu;
                    active_fng = main_menu;
                    selected = 0;
                    confirmed = true;
                } else {
                    profile_created = false;
                    selected = 0;
                    confirmed = false;
                }
                redraw = true;
            }
        } else if (screen == FrontendScreen::Options) {
            if (language_catalog.count != 0) {
                if (up_pressed) {
                    selected = selected == 0
                        ? language_catalog.count - 1 : selected - 1;
                    confirmed = false;
                    redraw = true;
                }
                if (down_pressed) {
                    selected = (selected + 1) % language_catalog.count;
                    confirmed = false;
                    redraw = true;
                }
                if (circle_pressed) {
                    screen = FrontendScreen::MainMenu;
                    active_fng = main_menu;
                    selected = 2;
                    confirmed = false;
                    redraw = true;
                }
                if (cross_pressed &&
                    nfsmw::assets::select_language(selected)) {
                    language_catalog.selected = selected;
                    menu_texts = nfsmw::assets::read_main_menu_texts();
                    const bool title_ok = renderer.refresh_language_fonts(language_catalog);
                    confirmed = title_ok;
                    redraw = true;
                }
            }
        } else {
            if (up_pressed) {
                if (screen == FrontendScreen::MainMenu) {
                    selected = selected == 0 ? 3 : selected - 1;
                }
                confirmed = false;
                redraw = true;
            }
            if (left_pressed && screen == FrontendScreen::MainMenu) {
                selected = selected == 0 ? 3 : selected - 1;
                confirmed = false;
                redraw = true;
            }
            if (right_pressed && screen == FrontendScreen::MainMenu) {
                selected = (selected + 1) % 4;
                confirmed = false;
                redraw = true;
            }
            if (down_pressed) {
                if (screen == FrontendScreen::MainMenu) {
                    selected = (selected + 1) % 4;
                }
                confirmed = false;
                redraw = true;
            }
            if (circle_pressed && screen != FrontendScreen::MainMenu) {
                screen = FrontendScreen::MainMenu;
                active_fng = main_menu;
                selected = 0;
                confirmed = false;
                redraw = true;
            }
            if (cross_pressed) {
                const nfsmw::assets::FrontendDispatch dispatch =
                    nfsmw::assets::resolve_frontend_callback(active_fng, selected);
                const bool executed = execute_frontend_callback(
                    dispatch, active_fng, screen);
                if (dispatch.action == nfsmw::assets::FrontendAction::Exit) {
                    break;
                }
                if (dispatch.action == nfsmw::assets::FrontendAction::OpenQuickRace &&
                    executed && drive_screen.open()) {
#ifdef NFSMW_VITA_GPU
                    // Keep the software framebuffer as a safe fallback if
                    // vita2d cannot reserve its GPU pools on a given Vita3K
                    // configuration.
                    (void)vita_backend.initialize();
                    sceClibPrintf("[NFS-VITA-GPU] ready=%u\n",
                                  vita_backend.ready() ? 1u : 0u);
#endif
                    drive_active = true;
                }
                if (screen == FrontendScreen::Options) {
                    selected = language_catalog.selected;
                }
                confirmed = executed;
                redraw = !drive_active;
            }
        }

        // The PC frontend enters its attract movie after a period without
        // input. Keep this independent from the boot movie chain: pressing a
        // button during the attract movie returns to the screen that launched
        // it, and finishing the movie does the same.
        const bool any_input = start_pressed || cross_pressed || up_pressed ||
                               down_pressed || left_pressed || right_pressed ||
                               circle_pressed;
        if (screen == FrontendScreen::PressStart ||
            screen == FrontendScreen::MainMenu) {
            if (any_input) {
                idle_frames = 0;
            } else if (idle_frames < 0xffffffffu) {
                ++idle_frames;
            }
            if (idle_frames >= 60u * 15u) {
                movie_return_screen = screen;
                movie_return_selected = selected;
                if (open_movie_stage(2)) {
                    screen = FrontendScreen::Bootup;
                    active_fng = press_start_fng;
                    video_frame_ready = current_video->decode_next(
                        video_pixels,
                        sizeof(video_pixels) / sizeof(video_pixels[0]),
                        kVideoWidth, kVideoHeight);
                    boot_frames = 0;
                    video_frame_accumulator = 0;
                    idle_frames = 0;
                    redraw = true;
                } else {
                    // Do not retry every frame when an optional attract file
                    // is absent from an older package.
                    idle_frames = 0;
                }
            }
        } else if (screen != FrontendScreen::Bootup) {
            idle_frames = 0;
        }

        if (redraw && !drive_active) {
            if (screen == FrontendScreen::Bootup && video_frame_ready) {
                renderer.video(video_pixels, kVideoWidth, kVideoHeight);
            } else {
        renderer.draw(active_fng, menu_texts, language_catalog, screen, selected, confirmed, profile_created);
            }
        }
        previous_buttons = pad.buttons;
        sceDisplayWaitVblankStart();
    }

#ifdef NFSMW_VITA_GPU
    vita_backend.shutdown();
#endif
    if (audio_port >= 0) {
        sceAudioOutOutput(audio_port, nullptr);
        sceAudioOutReleasePort(audio_port);
    }
    sceKernelExitProcess(0);
    return 0;
}
}
