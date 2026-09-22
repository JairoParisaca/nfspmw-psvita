#!/usr/bin/env bash
set -euo pipefail

# Creates a small VPK plus an external-data directory. The VPK contains only
# the executable and SFO; game resources are copied to nfsmw/ for manual
# installation at ux0:/data/nfsmw/.

GAME_ROOT="${1:-}"
WORK_ROOT="${NFSMW_PORT_WORK_ROOT:-/mnt/d/Pryectos PSVITA/.nfsmw-work}"
BUILD_ROOT="${2:-$WORK_ROOT/vita}"
PACKAGE_ROOT="${3:-$WORK_ROOT/vita-package}"
COPY_MODE="${NFSMW_COPY_MODE:-minimal}"
MENU_VEHICLE="${NFSMW_MENU_VEHICLE:-BMWM3GTRE46}"
FRONTEND_PROBE_ROOT="${NFSMW_FRONTEND_PROBE_ROOT:-$WORK_ROOT/frontend-probe}"
WORLD_PACK_ROOT="${NFSMW_WORLD_PACK_ROOT:-}"
WORLD_TEXTURE_ROOT="${NFSMW_WORLD_TEXTURE_ROOT:-}"
PLAYER_VEHICLE_ROOT="${NFSMW_PLAYER_VEHICLE_ROOT:-}"
OPPONENT_ROOT="${NFSMW_OPPONENT_ROOT:-}"
POLICE_ROOT="${NFSMW_POLICE_ROOT:-}"
EVENT_CATALOG_ROOT="${NFSMW_EVENT_CATALOG_ROOT:-}"

# CMake can find VitaSDK through CMAKE_TOOLCHAIN_FILE, but this script invokes
# vita-mksfoex/vita-pack-vpk by name. Make the package step use the same SDK
# selected by the caller instead of depending on a previously configured PATH.
if [[ -n "${VITASDK:-}" && -d "$VITASDK/bin" ]]; then
    export PATH="$VITASDK/bin:$PATH"
fi

for vita_tool in vita-mksfoex vita-pack-vpk; do
    if ! command -v "$vita_tool" >/dev/null 2>&1; then
        echo "No se encontró $vita_tool. Define VITASDK y verifica que exista: \$VITASDK/bin/$vita_tool" >&2
        exit 1
    fi
done

if [[ -z "$GAME_ROOT" ]]; then
    echo "Uso: $0 <ruta-juego> [build-vita] [carpeta-salida]" >&2
    echo "Modo pista opcional: NFSMW_COPY_MODE=drive $0 <ruta-juego>" >&2
    echo "Modo completo opcional: NFSMW_COPY_MODE=all $0 <ruta-juego>" >&2
    echo "Pack espacial opcional: NFSMW_WORLD_PACK_ROOT=/ruta/stream-world-v1-standalone $0 <ruta-juego>" >&2
    echo "Texturas espaciales opcionales: NFSMW_WORLD_TEXTURE_ROOT=/ruta/world-textures-v4-compressed-standalone $0 <ruta-juego>" >&2
    echo "Coche jugador opcional: NFSMW_PLAYER_VEHICLE_ROOT=/ruta/BMWM3GTRE46 $0 <ruta-juego>" >&2
    echo "Modelos rivales opcionales: NFSMW_OPPONENT_ROOT=/ruta/opponents $0 <ruta-juego>" >&2
    echo "Modelo policial opcional: NFSMW_POLICE_ROOT=/ruta/police $0 <ruta-juego>" >&2
    echo "Catálogo de eventos opcional: NFSMW_EVENT_CATALOG_ROOT=/ruta/eventos $0 <ruta-juego>" >&2
    exit 2
fi

if [[ ! -f "$BUILD_ROOT/eboot.bin" ]]; then
    echo "No se encontró: $BUILD_ROOT/eboot.bin" >&2
    echo "Compila primero el objetivo Vita." >&2
    exit 1
fi

if [[ ! -d "$GAME_ROOT" ]]; then
    echo "No se encontró la instalación: $GAME_ROOT" >&2
    exit 1
fi

mkdir -p "$PACKAGE_ROOT/nfsmw/GLOBAL"
mkdir -p "$PACKAGE_ROOT/nfsmw/FRONTEND"
mkdir -p "$PACKAGE_ROOT/nfsmw/FRONTEND/fng"
mkdir -p "$PACKAGE_ROOT/nfsmw/FRONTEND/PLATFORMS"
mkdir -p "$PACKAGE_ROOT/nfsmw/LANGUAGES"
mkdir -p "$PACKAGE_ROOT/nfsmw/MOVIES"
mkdir -p "$PACKAGE_ROOT/nfsmw/WORLD"
# Do not leave stale VP6 files from a previous package beside the converted
# movies; runtime selection must be deterministic.
find "$PACKAGE_ROOT/nfsmw/MOVIES" -maxdepth 1 -type f -delete
cp -f "$BUILD_ROOT/eboot.bin" "$PACKAGE_ROOT/eboot.bin"

copy_required_global() {
    local name="$1"
    local source="$GAME_ROOT/GLOBAL/$name"
    if [[ ! -f "$source" ]]; then
        echo "Falta el recurso requerido: $source" >&2
        exit 1
    fi
    cp -f "$source" "$PACKAGE_ROOT/nfsmw/GLOBAL/$name"
}

copy_required_frontend() {
    local name="$1"
    local source="$GAME_ROOT/FRONTEND/$name"
    if [[ ! -f "$source" ]]; then
        echo "Falta el recurso requerido: $source" >&2
        exit 1
    fi
    cp -f "$source" "$PACKAGE_ROOT/nfsmw/FRONTEND/$name"
}

copy_required_language() {
    local name="$1"
    local source="$GAME_ROOT/LANGUAGES/$name"
    if [[ ! -f "$source" ]]; then
        echo "Falta el idioma requerido: $source" >&2
        exit 1
    fi
    cp -f "$source" "$PACKAGE_ROOT/nfsmw/LANGUAGES/$name"
}

copy_required_asset() {
    local relative_path="$1"
    local source="$GAME_ROOT/$relative_path"
    if [[ ! -f "$source" ]]; then
        echo "Falta el recurso requerido: $source" >&2
        exit 1
    fi
    mkdir -p "$PACKAGE_ROOT/nfsmw/$(dirname "$relative_path")"
    cp -f "$source" "$PACKAGE_ROOT/nfsmw/$relative_path"
}

copy_optional_extracted_frontend() {
    local source_root="$FRONTEND_PROBE_ROOT"
    if [[ -d "$source_root/frontb/fng" ]]; then
        source_root="$source_root/frontb/fng"
    fi
    if [[ ! -d "$source_root" ]]; then
        return 0
    fi
    local copied=0
    while IFS= read -r -d '' fng_file; do
        cp -f "$fng_file" "$PACKAGE_ROOT/nfsmw/FRONTEND/fng/$(basename "$fng_file")"
        copied=$((copied + 1))
    done < <(find "$source_root" -maxdepth 1 -type f -iname '*.fng' -print0)
    if [[ "$copied" -gt 0 ]]; then
        echo "FNG originales extraídos copiados: $copied"
    fi
}

copy_optional_world_pack() {
    if [[ -z "$WORLD_PACK_ROOT" ]]; then
        return 0
    fi
    if [[ ! -f "$WORLD_PACK_ROOT/world.nfi" ||
          ! -f "$WORLD_PACK_ROOT/world.nfp" ]]; then
        echo "El pack espacial debe contener world.nfi y world.nfp: $WORLD_PACK_ROOT" >&2
        exit 1
    fi
    cp -f "$WORLD_PACK_ROOT/world.nfi" "$PACKAGE_ROOT/nfsmw/WORLD/world.nfi"
    cp -f "$WORLD_PACK_ROOT/world.nfp" "$PACKAGE_ROOT/nfsmw/WORLD/world.nfp"
    if [[ -f "$WORLD_PACK_ROOT/world-export.json" ]]; then
        cp -f "$WORLD_PACK_ROOT/world-export.json" "$PACKAGE_ROOT/nfsmw/WORLD/world-export.json"
    fi
    if [[ -f "$WORLD_PACK_ROOT/world-materials.json" ]]; then
        cp -f "$WORLD_PACK_ROOT/world-materials.json" "$PACKAGE_ROOT/nfsmw/WORLD/world-materials.json"
    fi
    if [[ -f "$WORLD_PACK_ROOT/traffic.nft" ]]; then
        cp -f "$WORLD_PACK_ROOT/traffic.nft" "$PACKAGE_ROOT/nfsmw/WORLD/traffic.nft"
        echo "Red de tráfico NFTR copiada: $PACKAGE_ROOT/nfsmw/WORLD/traffic.nft"
    fi
    if [[ -f "$WORLD_PACK_ROOT/first.nfr" ]]; then
        cp -f "$WORLD_PACK_ROOT/first.nfr" "$PACKAGE_ROOT/nfsmw/WORLD/first.nfr"
        echo "Ruta de carrera NFR1 copiada: $PACKAGE_ROOT/nfsmw/WORLD/first.nfr"
    fi
    if [[ -d "$WORLD_PACK_ROOT/TRAFFIC" ]]; then
        mkdir -p "$PACKAGE_ROOT/nfsmw/WORLD/TRAFFIC"
        cp -R "$WORLD_PACK_ROOT/TRAFFIC/." "$PACKAGE_ROOT/nfsmw/WORLD/TRAFFIC/"
        echo "Modelos de tráfico NFCT copiados: $PACKAGE_ROOT/nfsmw/WORLD/TRAFFIC"
    fi
    if [[ -d "$WORLD_PACK_ROOT/EVENTS" ]]; then
        mkdir -p "$PACKAGE_ROOT/nfsmw/WORLD/EVENTS"
        cp -R "$WORLD_PACK_ROOT/EVENTS/." "$PACKAGE_ROOT/nfsmw/WORLD/EVENTS/"
        echo "Rutas de eventos NFR1 copiadas: $PACKAGE_ROOT/nfsmw/WORLD/EVENTS"
    fi
    if [[ -d "$WORLD_PACK_ROOT/POLICE" ]]; then
        mkdir -p "$PACKAGE_ROOT/nfsmw/WORLD/POLICE"
        cp -R "$WORLD_PACK_ROOT/POLICE/." "$PACKAGE_ROOT/nfsmw/WORLD/POLICE/"
        echo "Modelos policiales NFCT copiados: $PACKAGE_ROOT/nfsmw/WORLD/POLICE"
    fi
    echo "Pack espacial NFWI/NFWT copiado: $PACKAGE_ROOT/nfsmw/WORLD"
}

copy_optional_player_vehicle() {
    local local_player_root="$PLAYER_VEHICLE_ROOT"
    if [[ -z "$local_player_root" && -n "$WORLD_PACK_ROOT" && -d "$WORLD_PACK_ROOT/PLAYER" ]]; then
        local_player_root="$WORLD_PACK_ROOT/PLAYER/BMWM3GTRE46"
    fi
    if [[ -z "$local_player_root" ]]; then
        return 0
    fi
    if [[ ! -f "$local_player_root/car.nfc" ||
          ! -f "$local_player_root/car.rgba" ]]; then
        echo "El coche jugador debe contener car.nfc y car.rgba: $local_player_root" >&2
        exit 1
    fi
    mkdir -p "$PACKAGE_ROOT/nfsmw/WORLD/PLAYER/BMWM3GTRE46"
    cp -f "$local_player_root"/car.nfc \
        "$PACKAGE_ROOT/nfsmw/WORLD/PLAYER/BMWM3GTRE46/car.nfc"
    cp -f "$local_player_root"/car.rgba \
        "$PACKAGE_ROOT/nfsmw/WORLD/PLAYER/BMWM3GTRE46/car.rgba"
    for metadata in car.nfa car.json; do
        if [[ -f "$local_player_root/$metadata" ]]; then
            cp -f "$local_player_root/$metadata" \
                "$PACKAGE_ROOT/nfsmw/WORLD/PLAYER/BMWM3GTRE46/$metadata"
        fi
    done
    echo "Coche jugador NFCT copiado: $PACKAGE_ROOT/nfsmw/WORLD/PLAYER/BMWM3GTRE46"
}

copy_optional_opponents() {
    local local_opponent_root="$OPPONENT_ROOT"
    if [[ -z "$local_opponent_root" && -n "$WORLD_PACK_ROOT" &&
          -d "$WORLD_PACK_ROOT/OPPONENTS" ]]; then
        local_opponent_root="$WORLD_PACK_ROOT/OPPONENTS"
    fi
    if [[ -z "$local_opponent_root" ]]; then
        return 0
    fi
    if [[ ! -d "$local_opponent_root" ]]; then
        echo "No existe el directorio de oponentes: $local_opponent_root" >&2
        exit 1
    fi
    mkdir -p "$PACKAGE_ROOT/nfsmw/WORLD/OPPONENTS"
    cp -R "$local_opponent_root/." "$PACKAGE_ROOT/nfsmw/WORLD/OPPONENTS/"
    echo "Modelos rivales NFCT copiados: $PACKAGE_ROOT/nfsmw/WORLD/OPPONENTS"
}

copy_optional_police() {
    local local_police_root="$POLICE_ROOT"
    if [[ -z "$local_police_root" && -n "$WORLD_PACK_ROOT" &&
          -d "$WORLD_PACK_ROOT/POLICE" ]]; then
        local_police_root="$WORLD_PACK_ROOT/POLICE"
    fi
    if [[ -z "$local_police_root" ]]; then
        return 0
    fi
    if [[ ! -d "$local_police_root" ]]; then
        echo "No existe el directorio policial: $local_police_root" >&2
        exit 1
    fi
    mkdir -p "$PACKAGE_ROOT/nfsmw/WORLD/POLICE"
    cp -R "$local_police_root/." "$PACKAGE_ROOT/nfsmw/WORLD/POLICE/"
    echo "Modelo policial NFCT copiado: $PACKAGE_ROOT/nfsmw/WORLD/POLICE"
}

copy_optional_event_catalog() {
    local local_event_root="$EVENT_CATALOG_ROOT"
    if [[ -z "$local_event_root" && -n "$WORLD_PACK_ROOT" &&
          -f "$WORLD_PACK_ROOT/events.nfe" ]]; then
        local_event_root="$WORLD_PACK_ROOT"
    fi
    if [[ -z "$local_event_root" ]]; then
        return 0
    fi
    if [[ ! -f "$local_event_root/events.nfe" ]]; then
        echo "El catálogo de eventos debe contener events.nfe: $local_event_root" >&2
        exit 1
    fi
    mkdir -p "$PACKAGE_ROOT/nfsmw/WORLD"
    cp -f "$local_event_root/events.nfe" "$PACKAGE_ROOT/nfsmw/WORLD/events.nfe"
    if [[ -f "$local_event_root/events.nfb" ]]; then
        cp -f "$local_event_root/events.nfb" "$PACKAGE_ROOT/nfsmw/WORLD/events.nfb"
    fi
    if [[ -f "$local_event_root/events.nfp" ]]; then
        cp -f "$local_event_root/events.nfp" "$PACKAGE_ROOT/nfsmw/WORLD/events.nfp"
    fi
    if [[ -f "$local_event_root/events.json" ]]; then
        cp -f "$local_event_root/events.json" "$PACKAGE_ROOT/nfsmw/WORLD/events.json"
    fi
    if [[ -f "$local_event_root/event-barriers.json" ]]; then
        cp -f "$local_event_root/event-barriers.json" "$PACKAGE_ROOT/nfsmw/WORLD/event-barriers.json"
    fi
    echo "Catálogo NFE1 copiado: $PACKAGE_ROOT/nfsmw/WORLD/events.nfe"
}

copy_optional_world_textures() {
    if [[ -z "$WORLD_TEXTURE_ROOT" ]]; then
        return 0
    fi
    if [[ ! -f "$WORLD_TEXTURE_ROOT/textures.nfi" ||
          ! -f "$WORLD_TEXTURE_ROOT/textures.nft" ]]; then
        echo "El pack de texturas debe contener textures.nfi y textures.nft: $WORLD_TEXTURE_ROOT" >&2
        exit 1
    fi
    mkdir -p "$PACKAGE_ROOT/nfsmw/WORLD/TEXTURES"
    cp -f "$WORLD_TEXTURE_ROOT/textures.nfi" "$PACKAGE_ROOT/nfsmw/WORLD/TEXTURES/textures.nfi"
    cp -f "$WORLD_TEXTURE_ROOT/textures.nft" "$PACKAGE_ROOT/nfsmw/WORLD/TEXTURES/textures.nft"
    for metadata in texture-map.json textures.json; do
        if [[ -f "$WORLD_TEXTURE_ROOT/$metadata" ]]; then
            cp -f "$WORLD_TEXTURE_ROOT/$metadata" "$PACKAGE_ROOT/nfsmw/WORLD/TEXTURES/$metadata"
        fi
    done
    echo "Pack de texturas espaciales copiado: $PACKAGE_ROOT/nfsmw/WORLD/TEXTURES"
}

copy_movie_candidate() {
    local name="$1"
    local source="$GAME_ROOT/MOVIES/$name"
    if [[ -f "$source" ]]; then
        cp -f "$source" "$PACKAGE_ROOT/nfsmw/MOVIES/$name"
        return 0
    fi
    return 1
}

copy_preconverted_movies() {
    local source_root="$1"
    local copied=0
    while IFS= read -r -d '' movie_file; do
        local movie_name
        movie_name="$(basename "$movie_file")"
        cp -f "$movie_file" "$PACKAGE_ROOT/nfsmw/MOVIES/$movie_name"
        copied=$((copied + 1))
    done < <(find "$source_root" -maxdepth 1 -type f \
        \( -iname '*_english_ntsc.avi' -o -iname '*_spanish_pal.avi' \) \
        -print0)
    if [[ "$copied" -eq 0 ]]; then
        return 1
    fi
    echo "Vídeos AVI preconvertidos copiados: $copied"
    return 0
}

convert_movie_candidate() {
    local name="$1"
    local source="$GAME_ROOT/MOVIES/$name"
    local output_name="${name%.vp6}.avi"
    local destination="$PACKAGE_ROOT/nfsmw/MOVIES/$output_name"
    if [[ ! -f "$source" ]]; then
        return 1
    fi
    if ! command -v ffmpeg >/dev/null 2>&1; then
        echo "No se encontró ffmpeg. Es necesario convertir $name a AVI para Vita." >&2
        echo "Instala FFmpeg en Ubuntu/WSL y vuelve a ejecutar este objetivo." >&2
        return 2
    fi
    echo "Convirtiendo $name -> $output_name"
    ffmpeg -hide_banner -loglevel error -y \
        -i "$source" \
        -map 0:v:0 -map 0:a? \
        -vf "scale=960:480:flags=bicubic" \
        -c:v mpeg4 -q:v 4 -pix_fmt yuv420p \
      -c:a pcm_s16le -ar 48000 -ac 2 \
        -f avi "$destination"
}

if [[ "$COPY_MODE" == "all" ]]; then
    # Copy asset/data files while leaving the original Windows executable and
    # DLLs out of the Vita data folder. Existing files are updated in place;
    # nothing outside PACKAGE_ROOT is modified.
    (
        cd "$GAME_ROOT"
        find . -type f \
            ! -iname '*.exe' \
            ! -iname '*.dll' \
            ! -iname '*.ocx' \
            -print0
    ) | while IFS= read -r -d '' relative_path; do
        relative_path="${relative_path#./}"
        destination="$PACKAGE_ROOT/nfsmw/$relative_path"
        mkdir -p "$(dirname "$destination")"
        cp -f "$GAME_ROOT/$relative_path" "$destination"
    done
else
    copy_required_global "GLOBALA.BUN"
    copy_required_global "GLOBALB.BUN"
    # These are the original frontend scene and player car used by the PC
    # main menu. They stay outside the VPK with the rest of the legal game
    # data and are consumed by the Vita menu renderer.
copy_required_asset "FRONTEND/PLATFORMS/PlatformCrib.BIN"
copy_required_asset "FRONTEND/PLATFORMS/NextGenSky.BIN"
copy_required_asset "FRONTEND/PLATFORMS/CAR_LOT.BIN"
copy_required_asset "FRONTEND/PLATFORMS/CAREER_SAFEHOUSE.BIN"
copy_required_asset "FRONTEND/PLATFORMS/CUSTOMIZATION_SHOP.BIN"
copy_required_asset "FRONTEND/PLATFORMS/CUSTOMIZATION_SHOP_BACKROOM.BIN"
    copy_required_asset "CARS/TEXTURES.BIN"
    copy_required_asset "CARS/$MENU_VEHICLE/GEOMETRY.BIN"
    copy_required_asset "CARS/$MENU_VEHICLE/PREVINYL.BIN"
    copy_required_asset "CARS/$MENU_VEHICLE/TEXTURES.BIN"
    copy_required_asset "CARS/$MENU_VEHICLE/VINYLS.BIN"
    copy_required_asset "GLOBAL/DYNTEX.BIN"
    copy_required_asset "GLOBAL/attributes.bin"
    copy_required_asset "GLOBAL/FE_ATTRIB.bin"
copy_required_frontend "FrontB.lzc"
copy_required_frontend "DEMO_FRONTEND.BUN"
    if [[ "$COPY_MODE" == "drive" ]]; then
        # Keep the original road data outside the VPK. The runtime can then
        # promote these legal resources into the bounded tile-pack format
        # without changing the frontend package or duplicating 534 MiB in
        # the executable distribution.
        copy_required_asset "TRACKS/L2RA.BUN"
        copy_required_asset "TRACKS/STREAML2RA.BUN"
        copy_required_asset "TRACKS/L2RA/TrackMaps.bin"
    fi
    copy_required_language "Spanish.bin"
    copy_required_language "English.bin"
    # The PC Multi16 selector works from language tables, not from the
    # Windows executable. This Vita package intentionally keeps only the two
    # language sets paired with the AVI collection: English and Spanish.
    # The PC language selector writes a registry value. Vita has no PC
    # registry, so the portable equivalent is an external one-line config.
    # Start new packages in Spanish; the in-game selector can overwrite it.
    printf 'Spanish\n' > "$PACKAGE_ROOT/nfsmw/language.cfg"
    # Prefer the MPEG-4 AVI collection generated by the port pipeline. The
    # user's previous MOVIES AVI folder contains VP60/VP6F streams (codec 91),
    # which the VitaSDK FFmpeg build cannot decode. Keep that folder as a
    # source only for the conversion command, never as a runtime package.
    movie_source_root="$GAME_ROOT/MOVIES MPEG4"
    if [[ ! -d "$movie_source_root" ]] || ! copy_preconverted_movies "$movie_source_root"; then
        echo "Falta MOVIES MPEG4: ejecuta tools/convert_movies_mpeg4.sh antes de empaquetar." >&2
        exit 1
    fi
    for required_movie in \
        ealogo_english_ntsc.avi ealogo_spanish_pal.avi \
        psa_english_ntsc.avi psa_spanish_pal.avi \
        attract_movie_english_ntsc.avi attract_movie_spanish_pal.avi; do
        if [[ ! -f "$PACKAGE_ROOT/nfsmw/MOVIES/$required_movie" ]]; then
            echo "Falta el vídeo requerido: $required_movie" >&2
            exit 1
        fi
    done
fi

# Prefer the host-extracted FEn files when the probe output is present. The
# Vita reader still falls back to FrontB.lzc, so this remains optional.
copy_optional_extracted_frontend
copy_optional_world_pack
copy_optional_player_vehicle
copy_optional_opponents
copy_optional_police
copy_optional_event_catalog
copy_optional_world_textures

vita-mksfoex \
    -s TITLE_ID=BALA00001 \
    -s APP_VER=01.00 \
    "NFSMW Vita Visual Test" \
    "$PACKAGE_ROOT/param.sfo"

vita-pack-vpk \
    -s "$PACKAGE_ROOT/param.sfo" \
    -b "$PACKAGE_ROOT/eboot.bin" \
    "$PACKAGE_ROOT/nfsmw_vita_visual_test.vpk"

echo
echo "Paquete creado:"
echo "  VPK:  $PACKAGE_ROOT/nfsmw_vita_visual_test.vpk"
echo "  Datos: $PACKAGE_ROOT/nfsmw/"
echo
echo "Copia el contenido de nfsmw/ a ux0:/data/nfsmw/ usando VitaShell."
