#pragma once
#include <cstdint>
namespace nfsmw::frontend {
enum class FrontendScreen : std::uint8_t {
    Bootup,
    PressStart,
    ProfileManager,
    MainMenu,
    Career,
    Garage,
    QuickRace,
    Options,
};
}
