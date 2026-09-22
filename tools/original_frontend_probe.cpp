#include "nfsmw/assets/resources.hpp"

#include <cstdint>
#include <iostream>
#include <vector>

int main() {
    const nfsmw::assets::FngUiSummary main_menu =
        nfsmw::assets::read_main_menu_fng();
    const nfsmw::assets::FngUiSummary crib_login =
        nfsmw::assets::read_frontend_fng("RapSheetLogin.fng");

    std::vector<std::uint32_t> pixels(1024u * 1024u);
    const nfsmw::assets::TpkTextureProbe logo =
        nfsmw::assets::read_frontend_texture(
            "MW_Logo", pixels.data(), pixels.size());
    const nfsmw::assets::TpkTextureProbe base_poly =
        nfsmw::assets::read_frontend_texture(
            "BasePoly", pixels.data(), pixels.size());
    char globala_path[512]{};
    char globalb_path[512]{};
    nfsmw::assets::TpkTextureProbe global_logo;
    nfsmw::assets::TpkTextureProbe global_base_poly;
    nfsmw::assets::TpkTextureProbe global_logo_named;
    nfsmw::assets::TpkTextureProbe global_base_poly_named;
    nfsmw::assets::TpkTextureProbe globalb_lock_named;
    if (nfsmw::assets::resolve_data_path("GLOBAL/GLOBALA.BUN",
                                         globala_path,
                                         sizeof(globala_path))) {
        global_logo = nfsmw::assets::read_global_texture(
            globala_path, 0u, 0u, pixels.data(), pixels.size());
        global_base_poly = nfsmw::assets::read_global_texture(
            globala_path, 0u, 4u, pixels.data(), pixels.size());
        global_logo_named = nfsmw::assets::read_global_texture_named(
            globala_path, "MW_LOGO", pixels.data(), pixels.size());
        global_base_poly_named = nfsmw::assets::read_global_texture_named(
            globala_path, "BASEPOLY", pixels.data(), pixels.size());
    }
    if (nfsmw::assets::resolve_data_path("GLOBAL/GLOBALB.BUN", globalb_path,
                                         sizeof(globalb_path))) {
        // LOCK lives in the first GlobalB resource. Resolving it by name
        // exercises the multi-BPACK path instead of relying on record order.
        globalb_lock_named = nfsmw::assets::read_global_texture_named(
            globalb_path, "LOCK", pixels.data(), pixels.size());
    }

    std::cout << "main_menu.read_ok=" << (main_menu.read_ok ? 1 : 0)
              << " objects=" << main_menu.object_count
              << " images=" << main_menu.image_count
              << " states=" << main_menu.state_count << "\n";
    std::cout << "rap_sheet_login.read_ok=" << (crib_login.read_ok ? 1 : 0)
              << " objects=" << crib_login.object_count << "\n";
    std::cout << "logo.texture_ok=" << (logo.texture_ok ? 1 : 0)
              << " dimensions=" << logo.width << 'x' << logo.height
              << " compression=0x" << std::hex << logo.compression
              << std::dec << "\n";
    std::cout << "base_poly.texture_ok=" << (base_poly.texture_ok ? 1 : 0)
              << " dimensions=" << base_poly.width << 'x' << base_poly.height
              << " compression=0x" << std::hex << base_poly.compression
              << std::dec << "\n";
    std::cout << "global_logo.texture_ok="
              << (global_logo.texture_ok ? 1 : 0)
              << " read_ok=" << (global_logo.read_ok ? 1 : 0)
              << " metadata_ok=" << (global_logo.metadata_ok ? 1 : 0)
              << " dimensions=" << global_logo.width << 'x' << global_logo.height
              << " image_offset=" << global_logo.image_offset
              << " image_size=" << global_logo.image_size
              << " compression=0x" << std::hex << global_logo.compression
              << std::dec << "\n";
    std::cout << "global_base_poly.texture_ok="
              << (global_base_poly.texture_ok ? 1 : 0)
              << " read_ok=" << (global_base_poly.read_ok ? 1 : 0)
              << " metadata_ok=" << (global_base_poly.metadata_ok ? 1 : 0)
              << " dimensions=" << global_base_poly.width << 'x'
              << global_base_poly.height
              << " image_offset=" << global_base_poly.image_offset
              << " image_size=" << global_base_poly.image_size
              << " compression=0x" << std::hex
              << global_base_poly.compression << std::dec << "\n";
    std::cout << "global_logo_named.texture_ok="
              << (global_logo_named.texture_ok ? 1 : 0)
              << " index=" << global_logo_named.texture_index
              << " name=" << global_logo_named.name << "\n";
    std::cout << "global_base_poly_named.texture_ok="
              << (global_base_poly_named.texture_ok ? 1 : 0)
              << " index=" << global_base_poly_named.texture_index
              << " name=" << global_base_poly_named.name << "\n";
    std::cout << "globalb_lock_named.texture_ok="
              << (globalb_lock_named.texture_ok ? 1 : 0)
              << " index=" << globalb_lock_named.texture_index
              << " name=" << globalb_lock_named.name << "\n";

    return main_menu.read_ok && global_logo.texture_ok &&
                   global_logo_named.texture_ok &&
                   global_base_poly_named.texture_ok &&
                   globalb_lock_named.texture_ok
               ? 0
               : 1;
}
