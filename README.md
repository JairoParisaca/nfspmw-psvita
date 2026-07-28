# NFSMW PS Vita — primer núcleo de port

Este proyecto reconstruye una ejecución nativa para PS Vita a partir de la
ingeniería inversa pública/comunitaria de NFSMW 2005 y de los recursos de una
copia legal del usuario.

No se copia `speed.exe`, DLLs ni recursos del juego dentro de este repositorio.
La instalación del juego se usa como una ruta externa de datos durante el
desarrollo y el usuario debe conservarla legalmente.

## Estado actual

La primera pieza es `nfsmw_asset_probe`, una herramienta portable que:

- recorre la instalación sin modificarla;
- reconoce VPAK, JDLZ v2 y contenedores EA bChunk/BPACK;
- comprueba tamaños declarados sin cargar archivos completos en memoria;
- resume extensiones y volumen de datos para planificar streaming en Vita.

También incluye `nfsmw_jdlz_test`, una implementación con comprobaciones de
límites del descompresor JDLZ v2 que usa el juego.

`nfsmw_bchunk_scan` indexa headers BPACK, manifest y payload dentro de un
`.BUN`/`.BIN`. No extrae ni duplica los datos; produce offsets y tamaños para
que el futuro streamer pueda leer sólo el recurso solicitado.

`nfsmw_resource_index` enlaza el nombre de recurso del manifest con el rango
de bytes de su bloque `33320002` dentro del archivo original.

`nfsmw_resource_read` demuestra el acceso de streaming: hace `seek` al offset
resuelto y lee sólo el rango pedido, sin cargar el `.BUN` completo.

La primera capa del streamer está en `nfsmw_stream_cache_test`: usa una cola
priorizada (`High`, `Normal`, `Low`) y una caché LRU con presupuesto fijo en
bytes. La implementación es síncrona para poder probarla en el host; su API ya
está separada para conectarla a un hilo de carga de Vita más adelante.

`nfsmw_tpk_probe` empieza a interpretar los recursos clasificados como
`.TPK`, `TEXTURES.BIN` o `VINYLS.BIN`. Lee el recurso por ventanas y reconoce
los encabezados `HUFF` y `RAWW`. `nfsmw_huff_test` decodifica un bloque HUFF
completo hasta el siguiente bloque, valida su tamaño de salida y puede guardar
el resultado. La implementación es C++ portable para ARM/Vita y sigue la
referencia pública de EA/EAC, sin ejecutar el helper x86 de las herramientas de
PC.

El registro de 156 bytes de metadatos de textura ya se puede leer desde un
payload RAWW: nombre, dimensiones, hash, formato DXT1/DXT3/DXT5 (además de
ARGB/P8) y tamaño de píxeles esperado. Todavía no se suben texturas a VitaGL.

En `GEOMETRY.BIN` ya está confirmado el mapeo de mallas de la versión analizada:
un descriptor `0x00134B02` es seguido por una tabla `0x00134B03` de índices
little-endian de 16 bits y una tabla `0x00134B01` de vértices. Esta última tiene
un prefijo de alineación compuesto por `0x11` y después registros de 36 bytes:
`position XYZ`, `normal XYZ`, atributo/color de 32 bits y coordenadas `UV`.
La sonda enlaza 95 descriptores con sus tablas, y la API de lectura por rango
permite cargar cada tabla sin copiar `GEOMETRY.BIN` completo.

Esto es deliberadamente anterior al renderizador: la Vita no puede ejecutar el
PE32/D3D9 original, por lo que el port necesita un cargador y una representación
propia de recursos antes de implementar mundo, vehículos o persecuciones.

## Compilar en Ubuntu/WSL2

```bash
export VITASDK="/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/vitasdk"
export PATH="$VITASDK/bin:$PATH"

cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release
cmake --build build-host --parallel 2
```

## Primer ejecutable Vita

El proyecto también contiene un `eboot.bin` de prueba. No es todavía el juego:
usa el framebuffer nativo, muestra una pantalla de color, cambia de color con
`CROSS` y termina con `START`. La compilación Vita debe poner el directorio de
salida en el filesystem Linux de WSL; así se evita el problema de permisos de
CMake al escribir directamente en `/mnt/d`:

```bash
export VITASDK="/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/vitasdk"
export PATH="$VITASDK/bin:$PATH"

cmake -S "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/nfsmw_psvita" \
  -B "$HOME/nfsmw-build-vita" \
  -DBUILD_VITA=ON \
  -DVITASDK="$VITASDK" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release

cmake --build "$HOME/nfsmw-build-vita" --parallel 2
```

El resultado será:

```text
/home/holaj/nfsmw-build-vita/eboot.bin
```

También se puede generar el VPK y la carpeta externa `nfsmw/` desde CMake.
Configura la ruta de la instalación una sola vez:

```bash
cmake -S "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/nfsmw_psvita" \
  -B "$HOME/nfsmw-build-vita" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DNFSMW_GAME_ROOT="/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition" \
  -DNFSMW_PACKAGE_ROOT="$HOME/nfsmw-vita-package" \
  -DNFSMW_COPY_MODE=minimal

cmake --build "$HOME/nfsmw-build-vita" \
  --target nfsmw_vita_package \
  --parallel 2
```

El objetivo crea:

```text
$HOME/nfsmw-vita-package/nfsmw_vita_visual_test.vpk
$HOME/nfsmw-vita-package/nfsmw/GLOBAL/GLOBALA.BUN
$HOME/nfsmw-vita-package/nfsmw/GLOBAL/GLOBALB.BUN
```

Si CMake ya estaba configurado sin `NFSMW_GAME_ROOT`, vuelve a ejecutar la
configuración con el comando anterior; no es necesario borrar el directorio
de build.

`minimal` es el modo recomendado para esta prueba. Además de los BUN, incluye
los recursos originales del frontend 3D (`PlatformCrib.BIN`) y del BMW M3 GTR
E46 (`CARS/BMWM3GTRE46/*`) para la escena del menú. También genera
`language.cfg` con `Spanish` como idioma inicial. El selector de idioma de PC
no se copia: ese programa sólo modifica el registro de Windows. Esta versión
del port expone English y Spanish, que son los dos idiomas con vídeos AVI
instalados.

Si existe la carpeta `MOVIES AVI` dentro de la instalación suministrada, el
empaquetador copia directamente sus AVI VP60 `*_english_ntsc.avi` y
`*_spanish_pal.avi`. Así se incluyen los vídeos de inicio, blacklist, historia
y tutoriales de ambos idiomas sin volver a convertirlos. El reproductor
prueba primero la variante del idioma elegido y contempla tanto `_ntsc` como
`_pal`; si falta una variante, usa el vídeo inglés como fallback.

Para mapear la escena 3D del menú y no tener que adivinar su cámara, se puede
ejecutar la sonda sobre `PlatformCrib.BIN`. La salida incluye los chunks,
tablas de vértices/índices y mallas que deben pasar al renderer de Vita:

```bash
cmake --build "$HOME/nfsmw-build-host" \
  --target nfsmw_tpk_probe \
  --parallel 2

"$HOME/nfsmw-build-host/nfsmw_tpk_probe" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/FRONTEND/PLATFORMS/PlatformCrib.BIN" \
  unused \
  > "$HOME/nfsmw-frontend-probe/PlatformCrib.geometry.txt"
```

## Inspeccionar el frontend real

`FRONTEND/FrontB.lzc` es un archivo JDLZ. La sonda host lo descomprime y lista
los nombres FNG que aparecen en el paquete, sin modificar la instalación
original:

```bash
cmake --build "$HOME/nfsmw-build-host" --target nfsmw_frontend_probe --parallel 2
mkdir -p out

"$HOME/nfsmw-build-host/nfsmw_frontend_probe" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/FRONTEND/FrontB.lzc" \
  out/FrontB.decompressed.bin
```

La salida debe mostrar el tamaño comprimido/descomprimido y una lista de
`fng:` y `fng_name:`. `fng_name:` es el catálogo reconstruido que elimina los
bytes de metadatos intercalados; todavía no sustituye al parser estructural de
FNG. El binario descomprimido se conserva sólo como artefacto de análisis;
el port final leerá `FrontB.lzc` desde `ux0:/data/nfsmw/FRONTEND/`.

Para extraer un FNG real desde los sub-JDLZ internos, por ejemplo el menú
principal:

```bash
cmake -S "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/nfsmw_psvita" \
  -B "$HOME/nfsmw-build-host" \
  -DCMAKE_BUILD_TYPE=Release

cmake --build "$HOME/nfsmw-build-host" \
  --target nfsmw_frontend_extract \
  --parallel 2

"$HOME/nfsmw-build-host/nfsmw_frontend_extract" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/FRONTEND/FrontB.lzc" \
  MainMenu.fng \
  "$HOME/nfsmw-frontend-probe/MainMenu.fng"
```

El archivo extraído se usa para analizar el formato FEng; no se modifica el
`FrontB.lzc` original.

Para inspeccionar la estructura del FNG extraído:

```bash
cmake --build "$HOME/nfsmw-build-host" \
  --target nfsmw_fng_probe \
  --parallel 2

"$HOME/nfsmw-build-host/nfsmw_fng_probe" \
  "$HOME/nfsmw-frontend-probe/MainMenu.fng"
```

Esta prueba identifica el encabezado FEng, las secciones `TypS`, `Res`,
`RsNm`/`RsRq` y los recursos originales usados por el menú.

Para analizar los objetos serializados del menú:

```bash
cmake --build "$HOME/nfsmw-build-host" \
  --target nfsmw_fng_objects_probe \
  --parallel 2

"$HOME/nfsmw-build-host/nfsmw_fng_objects_probe" \
  "$HOME/nfsmw-frontend-probe/MainMenu.fng" \
  > "$HOME/nfsmw-frontend-probe/MainMenu.objects.txt"
```

Esta sonda reconoce la sección `Obj`, sus pares `FOb`/`ObjD` y los campos
`Ot` (tipo), `Oh` (hash), `St` (etiqueta UTF-16), `PA` (enlace al padre) y
los registros de apariencia `SAD`. También enumera `Scrp`/`MsgR`, que son
candidatos de lógica de estado y transición. Los rectángulos obtenidos de
`SAD` se marcan como `rect_local_candidates` porque todavía falta confirmar
la composición con los contenedores padre.

La clasificación de tipos sigue la convención documentada por la comunidad
para FEng (imagen, etiqueta, contenedor, película, etc.); se usa como guía
para Most Wanted y se valida con los bytes de este FNG antes de conectarla al
renderer de Vita. La documentación comunitaria también describe el lienzo
lógico 640x480 y el direccionamiento por hashes, mientras que GlobalLib
confirma soporte de archivos Global/FNG de Most Wanted 2005.

Este `eboot.bin` todavía no es un port jugable completo, pero ya muestra una
primera pantalla interactiva: usa el logo y la textura EA reales, comprueba la
presencia de `loading_boot.fng` dentro de `GLOBALA.BUN` y ofrece un menú nativo
provisional controlado con cruceta, `CROSS` y `START`.

Para probar la primera escena visual, instala manualmente los datos en la Vita
(o en el directorio `ux0:` configurado por Vita3K):

```text
ux0:/data/nfsmw/GLOBAL/GLOBALA.BUN
ux0:/data/nfsmw/GLOBAL/GLOBALB.BUN
```

La aplicación busca primero `ux0:/data/nfsmw/` y después prueba
`app0:/data/` como respaldo. De ese modo los BUN grandes no se duplican dentro
del VPK. La aplicación localiza `Global\\GlobalMessageTextures.tpk` en
`GLOBALA.BUN` y `Global\\GlobalTextures.tpk` en `GLOBALB.BUN`, lee sus
registros TPK `33310004` y decodifica desde sus payloads `33320002` el logo
original de MW y la textura `EA`.

La integración Vita ya descomprime `FrontB.lzc` en tiempo de ejecución,
selecciona el sub-JDLZ que contiene `MainMenu.fng` y reconstruye los pares
`FOb`/`ObjD`, incluyendo enlaces `PA`, etiquetas `St` y rectángulos `SAD`.
Como `MainMenu.fng` contiene varios estados internos, la pantalla de arranque
renderiza por ahora únicamente el layout de boot verificado; no mezcla las
etiquetas de estadísticas y diálogos que pertenecen a otros estados.

El analizador `nfsmw_fng_message_probe` recorre los registros `MsgR` y sus
campos `Mi`, `MC`, `Ri`, `Ru` y `Rt`. En el `MainMenu.fng` de esta versión,
los valores `Mi` son identificadores de enrutamiento de mensajes y no aparecen
como claves directas en la tabla de `English.bin`; por eso no se convierten a
texto por simple búsqueda. Las etiquetas visibles del arranque sí están
identificadas en la tabla de etiquetas: `MAIN_CAREER` (`0x5815a2b5`),
`MAIN_QUICK_RACE` (`0x54020a7a`) y `MAIN_OPTIONS` (`0x19a8c0af`), mientras que
`English.bin` proporciona sus cadenas localizadas y `Exit` (`0xa9950b93`).
El ejecutable Vita ya lee esos cuatro textos desde `ux0:/data/nfsmw/` y sólo
usa los literales incorporados si falta el archivo de idioma. La asignación
estructural de receptores MsgR ya está reconstruida; el siguiente trabajo es
conectar esos receptores con callbacks de juego para activar las transiciones
completas a carrera, garaje y opciones.

La selección de idioma del prototipo prefiere `LANGUAGES/Spanish.bin` y cae a
`LANGUAGES/English.bin` si el primero no está disponible. Así se conservan
ambos idiomas sin duplicar el ejecutable. Las cadenas españolas se leen con
los mismos hashes de etiquetas del frontend original.

La capa visual ahora usa los atlas originales: `FONT_MW_BODY` se obtiene del
registro DXT3 de `GlobalMessageTextures.tpk` y `FONT_MW_TITLE` del
`FrontEndTextures.tpk` incluido en el `FrontB.lzc` descomprimido. Como esos
atlas están empaquetados, el ejecutable también lee sus tablas `FNTF` desde
`GLOBALA.BUN` y el archivo de idioma elegido; cada entrada aporta coordenadas,
tamaño y avance de la letra. El texto se escala desde el lienzo lógico FEng de
640x480 hasta la pantalla Vita de 960x544. Si los métricos no están disponibles,
queda el bitmap de emergencia para no bloquear el arranque.

El repositorio comunitario [NFS-MW-Widescreen](https://github.com/ErjonKurti/NFS-MW-Widescreen)
se usó únicamente como referencia de relación de aspecto: su DLL y sus
parches de PC no se copian ni se ejecutan en Vita. La implementación Vita
mantiene el contenido FEng en coordenadas lógicas y aplica su propia
transformación al framebuffer.

La tabla de receptores ya se reconstruye en cada `FngUiSummary`: cada ruta
conserva el hash del mensaje `Mi`, el índice `Ri`, el receptor `Ru` y el tipo
`Rt`. El host la muestra como `receiver_route`. El ejecutable Vita ya tiene un
despachador que busca primero el `Ru` cuyo `Ri` coincide con la selección y
conserva esos hashes al ejecutar el callback de navegación:

```text
MainMenu[0] -> MC_ProfileManager.fng -> Career
MainMenu[1] -> Car_Select.fng          -> Quick Race
MainMenu[2] -> Options.fng             -> Options
Career[0]   -> GarageMain.fng           -> Garage
Circle      -> MainMenu.fng
```

Cuando todavía no existe coincidencia exacta entre `Ri` y la selección, se usa
el binding lógico comprobado del menú y se marca `exact_route_match` como
falso. Esto permite probar las transiciones sin inventar offsets de funciones
del ejecutable de PC; la siguiente pasada debe correlacionar cada `Ru` con sus
registros `Scrp` para retirar ese fallback.

Para repetir el cruce host entre el FNG y el idioma:

```bash
cmake --build "$HOME/nfsmw-build-host" \
  --target nfsmw_fng_message_probe \
  --parallel 2

"$HOME/nfsmw-build-host/nfsmw_fng_message_probe" \
  "$HOME/nfsmw-frontend-probe/MainMenu.fng" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/LANGUAGES/English.bin"
```

Para compilar el nuevo `eboot.bin` desde Ubuntu:

```bash
export VITASDK="/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/vitasdk"
export PROJECT="/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/nfsmw_psvita"

cmake -S "$PROJECT" \
  -B "$HOME/nfsmw-build-vita" \
  -DBUILD_VITA=ON \
  -DVITASDK="$VITASDK" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release

cmake --build "$HOME/nfsmw-build-vita" \
  --target eboot.bin-self \
  --parallel 2
```

El archivo generado queda en:

```text
$HOME/nfsmw-build-vita/eboot.bin
```

El empaquetador `tools/package_vita.sh` crea el VPK y la carpeta externa
`nfsmw/` en el mismo directorio. Por defecto copia los recursos necesarios
para el frontend y la primera escena 3D:

```bash
chmod +x tools/package_vita.sh
tools/package_vita.sh \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition" \
  "$HOME/nfsmw-build-vita" \
  "$HOME/nfsmw-vita-package"
```

El resultado será:

```text
$HOME/nfsmw-vita-package/nfsmw_vita_visual_test.vpk
$HOME/nfsmw-vita-package/nfsmw/GLOBAL/GLOBALA.BUN
$HOME/nfsmw-vita-package/nfsmw/GLOBAL/GLOBALB.BUN
$HOME/nfsmw-vita-package/nfsmw/LANGUAGES/English.bin
$HOME/nfsmw-vita-package/nfsmw/LANGUAGES/Spanish.bin
$HOME/nfsmw-vita-package/nfsmw/FRONTEND/FrontB.lzc
$HOME/nfsmw-vita-package/nfsmw/FRONTEND/PLATFORMS/PlatformCrib.BIN
$HOME/nfsmw-vita-package/nfsmw/CARS/BMWM3GTRE46/GEOMETRY.BIN
$HOME/nfsmw-vita-package/nfsmw/language.cfg
```

Para generar una carpeta externa con todos los archivos de datos de la
instalación, excluyendo el ejecutable y las DLL de Windows, se puede usar:

```bash
NFSMW_COPY_MODE=all tools/package_vita.sh \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition" \
  "$HOME/nfsmw-build-vita" \
  "$HOME/nfsmw-vita-package-full"
```

Después de instalar el VPK, copia el contenido de la carpeta `nfsmw/` a
`ux0:/data/nfsmw/` mediante VitaShell. El VPK no contiene los BUN/BIN grandes;
el ejecutable los lee mediante `sceIoOpen` desde el almacenamiento externo.

Para una prueba rápida también se puede empaquetar `GLOBALA.BUN` y
`GLOBALB.BUN` bajo `app0:/data/GLOBAL/`; el resolvedor externo seguirá teniendo
prioridad cuando ambos existan:

```bash
mkdir -p "$HOME/nfsmw-vita-package"
cp "$HOME/nfsmw-build-vita/eboot.bin" "$HOME/nfsmw-vita-package/eboot.bin"
cd "$HOME/nfsmw-vita-package"

vita-mksfoex \
  -s TITLE_ID=BALA00001 \
  -s APP_VER=01.00 \
  "NFSMW Vita Visual Test" \
  param.sfo

vita-pack-vpk \
  -s param.sfo \
  -b eboot.bin \
  -a "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALA.BUN=data/GLOBAL/GLOBALA.BUN" \
  -a "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALB.BUN=data/GLOBAL/GLOBALB.BUN" \
  nfsmw_vita_visual_test.vpk
```

Una pantalla verde indica que los dos recursos y sus texturas fueron
decodificados. En el centro aparecerán el logo original de Most Wanted y la
textura `EA` ampliada. Una pantalla ámbar indica que sólo uno de los dos BUN o
formatos se pudo leer; una pantalla roja indica que no se incluyó ningún BUN o
que la ruta no coincide. Los tres indicadores inferiores representan
`GLOBALA`, `GLOBALB` y la escena completa.

Ejecutar contra la extracción limpia:

```bash
./build-host/nfsmw_asset_probe \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition"

./build-host/nfsmw_jdlz_test \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GlobalB.lzc"

./build-host/nfsmw_bchunk_scan \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALA.BUN" \
  out/globala.index.txt

./build-host/nfsmw_resource_index \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALB.BUN" \
  out/globalb.resources.index.txt

./build-host/nfsmw_resource_read \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALB.BUN" \
  "Global\\GlobalTextures.tpk" 0 64

./build-host/nfsmw_stream_cache_test \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALB.BUN" \
  "Global\\GlobalTextures.tpk" 0 64 1048576

./build-host/nfsmw_tpk_probe \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALB.BUN" \
  "Global\\GlobalTextures.tpk"

./build-host/nfsmw_tpk_probe \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/CARS/911GT2/GEOMETRY.BIN" \
  "GEOMETRY.BIN"

./build-host/nfsmw_huff_test \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/CARS/911GT2/PREVINYL.BIN" \
  "Vehicles\\Cars\\MW\\911GT2\\911GT2_precompvinyls.tpk" 0x78 \
  out/911gt2-vinyl-huff.bin

./build-host/nfsmw_texture_format_test
```

El `.vpk` no forma parte de esta primera etapa. Primero validaremos los
formatos y luego añadiremos el streamer, la capa gráfica y el bucle de juego.
