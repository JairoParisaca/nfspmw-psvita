#!/usr/bin/env bash
set -euo pipefail

GAME_ROOT="${1:-}"
if [[ -z "$GAME_ROOT" || ! -d "$GAME_ROOT" ]]; then
    echo "Uso: $0 /mnt/d/ruta/al/juego" >&2
    exit 2
fi

SOURCE_ROOT="$GAME_ROOT/MOVIES AVI"
DEST_ROOT="$GAME_ROOT/MOVIES MPEG4"
if [[ ! -d "$SOURCE_ROOT" ]]; then
    echo "No existe la carpeta de entrada: $SOURCE_ROOT" >&2
    exit 1
fi

if ! command -v ffmpeg >/dev/null 2>&1; then
    echo "No se encontró ffmpeg en Ubuntu." >&2
    exit 1
fi

mkdir -p "$DEST_ROOT"
shopt -s nullglob
inputs=(
    "$SOURCE_ROOT"/*_english_ntsc.avi
    "$SOURCE_ROOT"/*_spanish_pal.avi
)
if [[ "${#inputs[@]}" -eq 0 ]]; then
    echo "No se encontraron AVI English/Spanish en: $SOURCE_ROOT" >&2
    exit 1
fi

converted=0
for input in "${inputs[@]}"; do
    name="${input##*/}"
    output="$DEST_ROOT/$name"
    echo "Convirtiendo: $name"
    ffmpeg -hide_banner -loglevel error -y \
        -i "$input" \
        -map "0:v:0" -map "0:a:0?" \
        -vf "scale=960:480:flags=bicubic" \
        -c:v mpeg4 -q:v 4 -pix_fmt yuv420p \
        -c:a pcm_s16le -ar 48000 -ac 2 \
        -f avi "$output"
    converted=$((converted + 1))
done

echo "Conversión terminada: $converted archivos"
echo "Salida: $DEST_ROOT"
