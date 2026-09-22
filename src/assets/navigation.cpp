#include "asset_store_internal.hpp"
namespace nfsmw::assets {

FrontendDispatch AssetStore::resolve_frontend_callback(const FngUiSummary& fng,
                                           std::uint32_t selected) {
    FrontendDispatch result;

    // The FNG parser gives us the actual Ru records. Prefer a route whose
    // Ri value equals the logical item selected by the Vita menu. This is
    // the exact binding when the FEng receiver index is exposed directly.
    // Keep a positional candidate as diagnostic data only; the action still
    // comes from the verified menu contract below.
    const FngReceiverRoute* route = nullptr;
    for (std::size_t i = 0; i < fng.receiver_route_count; ++i) {
        if (fng.receiver_routes[i].receiver_index == selected) {
            route = &fng.receiver_routes[i];
            result.exact_route_match = true;
            break;
        }
    }
    if (route == nullptr && selected < fng.receiver_route_count) {
        route = &fng.receiver_routes[selected];
    }
    if (route != nullptr) {
        result.message_hash = route->message_hash;
        result.receiver_index = route->receiver_index;
        result.receiver_hash = route->receiver_hash;
        result.receiver_type = route->receiver_type;
    }

    // These are the real frontend destinations present in FrontB.lzc. The
    // route metadata above identifies the Ru input; this table supplies the
    // Vita-side callback that owns the transition and FNG load.
    if (std::strcmp(fng.fng_name, "MainMenu.fng") == 0) {
        switch (selected) {
        case 0:
            result.action = FrontendAction::OpenCareer;
            std::strncpy(result.target_fng, "MC_ProfileManager.fng",
                         sizeof(result.target_fng) - 1);
            break;
        case 1:
            result.action = FrontendAction::OpenQuickRace;
            std::strncpy(result.target_fng, "Car_Select.fng",
                         sizeof(result.target_fng) - 1);
            break;
        case 2:
            result.action = FrontendAction::OpenOptions;
            std::strncpy(result.target_fng, "Options.fng",
                         sizeof(result.target_fng) - 1);
            break;
        case 3:
            result.action = FrontendAction::Exit;
            break;
        default:
            break;
        }
    } else if (std::strcmp(fng.fng_name, "MC_ProfileManager.fng") == 0 &&
               selected == 0) {
        result.action = FrontendAction::OpenGarage;
        std::strncpy(result.target_fng, "GarageMain.fng",
                     sizeof(result.target_fng) - 1);
    }

    result.callback_found = result.action != FrontendAction::None;
    result.target_fng[sizeof(result.target_fng) - 1] = '\0';
    return result;
}

}
