#include "asset_store_internal.hpp"

namespace nfsmw::assets {

AssetStore& asset_store() { static AssetStore store; return store; }

LanguageCatalog read_language_catalog() { return asset_store().read_language_catalog(); }

bool select_language(std::uint32_t index) { return asset_store().select_language(index); }

bool resolve_data_path(const char* relative_path, char* resolved_path,
                       std::size_t resolved_capacity) { return asset_store().resolve_data_path(relative_path, resolved_path, resolved_capacity); }

bool contains_ascii_resource(const char* path, const char* resource_name) { return asset_store().contains_ascii_resource(path, resource_name); }

ReadProbe read_prefix(const char* path, std::uint8_t* buffer,
                      std::size_t capacity) { return asset_store().read_prefix(path, buffer, capacity); }

BunIndexSummary scan_bun_index(const char* path) { return asset_store().scan_bun_index(path); }

TpkTextureProbe read_global_texture(const char* bun_path,
                                    std::uint32_t resource_index,
                                    std::uint32_t texture_index,
                                    std::uint32_t* pixels,
                                    std::size_t pixel_capacity) { return asset_store().read_global_texture(bun_path, resource_index, texture_index, pixels, pixel_capacity); }

TpkTextureProbe read_global_texture_named(const char* bun_path,
                                          const char* texture_name,
                                          std::uint32_t* pixels,
                                          std::size_t pixel_capacity) { return asset_store().read_global_texture_named(bun_path, texture_name, pixels, pixel_capacity); }

TpkTextureProbe read_vehicle_texture(const char* path,
                                     const char* preferred_name,
                                     std::uint32_t* pixels,
                                     std::size_t pixel_capacity) { return asset_store().read_vehicle_texture(path, preferred_name, pixels, pixel_capacity); }

TpkTextureProbe read_frontend_texture(const char* texture_name,
                                      std::uint32_t* pixels,
                                      std::size_t pixel_capacity) { return asset_store().read_frontend_texture(texture_name, pixels, pixel_capacity); }

TpkTextureProbe read_world_texture(const char* world_path,
                                   const char* texture_name,
                                   std::uint32_t* pixels,
                                   std::size_t pixel_capacity) { return asset_store().read_world_texture(world_path, texture_name, pixels, pixel_capacity); }

TpkTextureProbe read_platform_texture(const char* texture_name,
                                      std::uint32_t* pixels,
                                      std::size_t pixel_capacity) { return asset_store().read_platform_texture(texture_name, pixels, pixel_capacity); }

FontMetricsProbe read_font_metrics(const char* path, const char* font_name) { return asset_store().read_font_metrics(path, font_name); }

FngUiSummary read_frontend_fng(const char* fng_name) { return asset_store().read_frontend_fng(fng_name); }

bool write_frontend_layout_map(const FngUiSummary* const* summaries,
                               std::size_t summary_count,
                               const char* output_path) { return asset_store().write_frontend_layout_map(summaries, summary_count, output_path); }

FngUiSummary read_main_menu_fng() { return asset_store().read_main_menu_fng(); }

MainMenuTextSet read_main_menu_texts() { return asset_store().read_main_menu_texts(); }

FrontendDispatch resolve_frontend_callback(const FngUiSummary& fng,
                                           std::uint32_t selected) { return asset_store().resolve_frontend_callback(fng, selected); }

}
