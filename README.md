# NFSMW PS Vita — primer núcleo de port

Versión del port: **0.3.1**. El historial está en
[`CHANGELOG.md`](CHANGELOG.md) y el valor de automatización en
[`VERSION`](VERSION). Los cambios de formato se incrementan por separado y
mantienen lectores compatibles cuando es posible.

Este proyecto reconstruye una ejecución nativa para PS Vita a partir de la
ingeniería inversa pública/comunitaria de NFSMW 2005 y de los recursos de una
copia legal del usuario.

No se copia `speed.exe`, DLLs ni recursos del juego dentro de este repositorio.
La instalación del juego se usa como una ruta externa de datos durante el
desarrollo y el usuario debe conservarla legalmente.

En el entorno actual las rutas de trabajo son:

```powershell
$env:NFSMW_PROJECT_ROOT = 'D:\Pryectos PSVITA\nfspmw-psvita'
$env:NFSMW_GAME_ROOT = 'D:\Pryectos PSVITA\Need for Speed Most Wanted'
$env:NFSMW_REFERENCE_ROOT = 'D:\Pryectos PSVITA\NFSMW-Vita-v0.01'
$env:NFSMW_PORT_WORK_ROOT = 'D:\Pryectos PSVITA\.nfsmw-work'
```

Los ejemplos antiguos de WSL sólo cambian la sintaxis de estas variables
(`D:\` se monta como `/mnt/d/`); no representan otra copia del proyecto ni
requieren descargar recursos adicionales.

## Estado actual

La base está separada por aplicación, recursos, render y plataforma. El mapa
de esa arquitectura y la comparación con el renderer del repositorio de
referencia están en [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). La hoja de
ruta por fases está en [docs/PORT_PLAN.md](docs/PORT_PLAN.md). La prueba
host `render_pipeline` valida el presupuesto de triángulos y el depth testing
del renderer portable, además de la cola ordenada, la caché de texturas y la
residencia incremental de sectores. El lector `world.nfi/world.nfp` valida el
pack espacial y `WorldRenderer` lo convierte en una escena acotada por frustum,
clipping y presupuesto de triángulos antes de rasterizarla. `WorldTexturePack`
y `WorldTextureCache` resuelven los materiales por NFTP sin acoplar el formato
de los recursos al renderer. `WorldScene` reúne lector, streaming, texturas y
renderer en una interfaz de actualización y dibujo; `DriveScene` añade la
misma frontera para la pantalla de conducción. La biblioteca `nfsmw_drive`
añade física de vehículo con
subpasos deterministas y lectura validada de rutas NFR1, sin incluir cabeceras
del SDK. `RaceRuntime` conecta ambos módulos con un estado de carrera explícito
(`Idle`, `Running`, `Finished`, `GroundMissing`) y mantiene el avance de gates
sin acoplar la física al lector de tiles.
El renderer expone además `RenderBackend`: el host conserva el rasterizador de
diagnóstico y Vita3K puede consumir la misma cola desde un backend GXM/vita2d.
El adaptador opcional `src/platform/vita/render_backend.cpp` mantiene una
caché fija de 32 texturas con filtrado lineal y envía lotes de 64 triángulos;
se habilita al
configurar Vita con `-DNFSMW_VITA_GPU=ON`, envía el HUD como overlay RGBA
después de la cola 3D y vuelve al software si la reserva de vita2d falla.
`TrafficGraph` ya valida el grafo `NFTR` de carreteras y permite muestrear
carriles para NPC sin cargar el archivo completo ni mezclar tráfico con el
renderer. `TrafficSimulation` sigue esos enlaces con anticipación limitada,
ajusta la velocidad a las curvas y mantiene distancia con el jugador y otros
vehículos; su `spawn_auto` selecciona carreteras de forma determinista dentro
de un rango seguro alrededor del jugador. `vehicle_contact` reutiliza una
colisión de dos círculos por carro,
impulsos simétricos y daño por cuadrantes para tráfico, carreras y futuras
props sin depender del backend de Vita.
`DriveRuntime` reúne streaming, suelo, física de free-roam o carrera y tráfico
en un ciclo común, dejando a la pantalla sólo la entrada, la cámara y el
backend de dibujo. `WorldRuntime` conserva además una caché fija de superficies
de carretera para que las consultas de suelo repetidas no recorran toda la
geometría residente. `render_world_map` aporta un overlay de carreteras y
marcadores con recorte y memoria del llamador, útil para recuperar el mapa de
conducción sin acoplarlo a Vita2D.
La pantalla también proyecta un retrovisor HUD acotado para los agentes que
quedan detrás del jugador; comparte el overlay RGBA del backend Vita2D y deja
el número de agentes visibles en `DriveFrameTelemetry`.
El catálogo opcional `NFE1` añade la cadena de eventos identificada en
`GLOBAL/gameplay.bin`: `CareerRuntime` mantiene desbloqueos, reintentos y
victorias sin cargar el vault completo, y `DriveScreen` lo descubre desde
`WORLD/events.nfe`.
Los descriptores de tipo persecución activan `PursuitRuntime`, que usa el NFTR
derivado del juego original para colocar hasta cinco patrullas, seguir la red
con la misma física del jugador y exponer heat, contacto, escape y bust sin
reservas dinámicas. `DriveScreen` dibuja un coche policial procedural cuando
todavía no existe un modelo policial convertido.
La progresión tiene además un `CareerStore` independiente de la simulación:
guarda dos ranuras NFS1 de tamaño fijo con secuencia, CRC32 y cinco mejores
tiempos por evento, y usa la ranura anterior como respaldo si la última
escritura se corrompe. El módulo se conecta al flujo de `DriveScreen`, que
carga `save` junto al pack y persiste las transiciones sin importar el formato
de guardado de PC.
Las rutas NFR1 de Sprint y Circuit también activan `RaceOpponentRuntime`: el
rival parte desde `opponent_start`, anticipa curvas, cede al jugador y usa una
maniobra de reversa acotada cuando se atasca. `RaceOpponentGridRuntime` añade
los demás `Opponents` del evento en una formación fija de hasta ocho vehículos,
con separación lateral y distancia limitada. Su progreso, velocidad, número de
recuperaciones y cantidad de rivales quedan visibles en la telemetría del
smoke. Cuando existe el sidecar `WORLD/events.nfp`, cada rival recibe su
`PresetRide` y su `SkillLevel`, `MinimumAIPerformance` y parámetros de
catch-up verificados en el `gameplay.bin` original. NFP1/v3 conserva ese
ajuste por rival y mantiene compatibilidad con sidecars v1/v2; si falta,
la parrilla usa la configuración portable base. `NumLaps` también se conserva
en NFE1 (de una a ocho vueltas), y el controlador repite la ruta cerrada sin
reservar memoria adicional.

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

`nfsmw_world_pack_probe` valida un directorio preparado con `world.nfi` y
`world.nfp`, y muestra el número de tiles, triángulos, versión espacial y
presupuesto de bytes antes de conectarlo al port.

`nfsmw_original_world_index` lee `TRACKS/STREAML2RA.BUN` por ventanas y genera
un índice JSON desechable con las raíces, objetos, descriptores de submalla y
secciones de instancias del mundo original. No extrae geometría ni modifica la
instalación. En la copia de trabajo actual valida 1.675 raíces (dos variantes
de encabezado), 947 secciones de escena, 77.783 instancias y 21.437
descriptores; esos metadatos son la entrada
para convertir el mundo a tiles propios sin depender del `world.json` privado
del repositorio de referencia:

```powershell
$env:NFSMW_PORT_WORK_ROOT = 'D:\Pryectos PSVITA\.nfsmw-work'
$indexer = "$env:NFSMW_PORT_WORK_ROOT\host-debug\nfsmw_original_world_index.exe"
$stream = "$env:NFSMW_GAME_ROOT\TRACKS\STREAML2RA.BUN"
$output = "$env:NFSMW_PORT_WORK_ROOT\original-index\stream-world-index.json"
New-Item -ItemType Directory -Force (Split-Path $output) | Out-Null
& $indexer $stream $output
```

La geometría del mismo archivo se puede convertir a un pack espacial propio
sin copiar el BUN al repositorio. El exportador usa `mmap`, mantiene los
límites de memoria del runtime y deja todos los resultados en la carpeta
temporal:

```powershell
$exporter = "$env:NFSMW_PROJECT_ROOT\tools\original_world_export.py"
$worldPack = "$env:NFSMW_PORT_WORK_ROOT\original-export\stream-world-v1-standalone"
python $exporter $env:NFSMW_GAME_ROOT $worldPack

$packProbe = "$env:NFSMW_PORT_WORK_ROOT\host-debug\nfsmw_world_pack_probe.exe"
& $packProbe $worldPack

$runtimeSmoke = "$env:NFSMW_PORT_WORK_ROOT\host-debug\nfsmw_original_world_runtime_smoke.exe"
& $runtimeSmoke $worldPack
```

Para repetir las cuatro etapas (índice, conversión, validación del pack y
render host) en una sola orden:

```powershell
$env:NFSMW_GAME_ROOT = 'D:\Pryectos PSVITA\Need for Speed Most Wanted'
$env:NFSMW_PORT_WORK_ROOT = 'D:\Pryectos PSVITA\.nfsmw-work'
powershell -ExecutionPolicy Bypass -File tools\build_world_pipeline.ps1
```

El parámetro opcional `-Textured` produce NFWI v3/NFWT v2 con UV e IDs de
material compactos; sin ese parámetro se conserva el pack v2 de diagnóstico.
`-MaxInstances 100` produce un pack pequeño para una prueba rápida; la
ejecución sin límite recorre toda la instalación.

La ejecución completa sobre la instalación local produce 18.555 tiles, 70.726
instancias estáticas deduplicadas y un pack geométrico de 327.809.640 bytes.
El exportador descubre 19.794 mallas mediante 20.358 grupos válidos, conserva
6.685.936 triángulos estáticos y separa 6.952 instancias dinámicas de barrera
en `event-barriers.json`; otras 35 referencias son sonidos, animaciones o
sombras que se omiten deliberadamente. La
fragmentación por celdas se hace recortando los triángulos en sus límites, por
lo que `TileStream` carga sectores acotados sin duplicar una cara completa en
todas las celdas que atraviesa. `world-export.json` conserva el inventario, el
origen y las limitaciones restantes. Las plantillas dinámicas
`TRACKBARRIERPLAYER`, `TRACKBARRIERTRAFFIC` y `TRACKBARRIERLOCKED` quedan fuera
del pack estático y sus transformaciones se escriben en
`event-barriers.json`; el runtime puede decidir su activación desde `events.nfb`
sin duplicarlas en cada celda. El pack no contiene una malla de colisión
separada y el runtime deriva el contacto básico de las caras casi verticales
residentes.
`world-materials.json` queda al lado del pack con los nombres, hashes e índices
de textura de las 19.794 mallas; esa frontera permite añadir materiales reales
sin rehacer el streaming geométrico.
Con `--textured`, el mismo límite y formato NFWI v3/NFWT v2 conserva UV y
materiales por triángulo; el lector valida la versión 3 y mantiene el límite
externo en 768 MiB sin cambiar la API de `WorldRuntime`.

El extractor `tools/original_world_texture_pack.py` prepara el atlas NFTP
desde los BPACK del juego. Busca por hash exacto en `TRACKS`, `GLOBAL` y el
resto de contenedores, y también intenta los registros comprimidos JDLZ/HUFF
con límites de tamaño antes de dejar un material en diagnóstico. En la
instalación local encontró 3.090 de los 3.116 hashes del mundo, generó
186.386.432 bytes RGBA8 a 128 px y dejó 26 hashes ausentes porque esta copia
no contiene un recurso de mundo decodificable para ellos. El resultado
validado queda en
`$NFSMW_PORT_WORK_ROOT/original-export/world-textures-v4-compressed-standalone`.

La primera capa del streamer está en `nfsmw_stream_cache_test`: usa una cola
priorizada (`High`, `Normal`, `Low`) y una caché LRU con presupuesto fijo en
bytes. La implementación es síncrona para poder probarla en el host; su API ya
está separada para conectarla a un hilo de carga de Vita más adelante.

La ruta de texturas del mundo ya comparte esa arquitectura: `WorldTexturePack`
lee `textures.nfi`/`textures.nft` bajo demanda y `WorldTextureCache` aplica el
presupuesto LRU antes de entregar `TextureView` a `WorldRuntime`. El probe y el
smoke usan la misma clase, por lo que el diagnóstico de aciertos, fallos y
residencia no depende de un lector alternativo. `DriveScreen` ya conecta esta
instancia al ciclo Quick Race de la aplicación Vita, mantiene los pools de
memoria fuera de las fachadas y admite `open_at` para probar un pack generado
desde el host. El backend GXM/vita2d ya consume la misma cola `RenderBackend`
y recibe el HUD como overlay, aunque su compilación ARM y medición en Vita3K
quedan pendientes hasta disponer de VitaSDK.
`DriveScene` añade la misma frontera para conducción: conecta `DriveRuntime`,
`RaceRuntime` y `TrafficSimulation` al mundo sin duplicar streaming ni el
callback de materiales.
`app/drive_hud` dibuja velocidad, nitro, tráfico, progreso de carrera y un
mini mapa acotado; la capa no conoce vita2d y puede cambiarse por las texturas
FNTF/HUD originales cuando se conecte el backend de Vita.
`tools/original_traffic_pack.py` convierte dos vehículos de tráfico de la
instalación PC (`TRAF4DSEDA` y `TRAFTAXI`) a `NFCT`/`NFAW` y un atlas `RGBA8`
de 512×512. El pipeline los deja en `WORLD/TRAFFIC` dentro de
`NFSMW_PORT_WORK_ROOT`; `DriveScreen` los carga con pools fijos y usa el
billboard existente si el pack opcional falta. `NFAW` conserva las piezas,
pivotes y radio de ruedas: el giro se acumula por agente y se aplica al modelo
sin mezclar esa animación con la física. Cuando `VehicleState::braking` se
activa, `DriveScreen` añade dos lámparas traseras procedurales dentro del mismo
batch acotado.
El mismo conversor acepta `--models BMWM3GTRE46`: recupera la malla del BMW
original, compone `VINYLS.BIN` sobre una base plateada cuando el material de
pintura es dinámico y genera 3.559 triángulos NFCT/NFAW. `DriveScreen` lo carga
de forma opcional desde `WORLD/PLAYER/BMWM3GTRE46`, anima ruedas, aplica giro y
añade luces de freno al coche del jugador sin aumentar el presupuesto del
mundo.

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

El pipeline completo también genera tráfico y una ruta reproducible. La orden
`tools\build_world_pipeline.ps1 -Textured -MaxInstances 64` ejecuta diez
etapas: índice, exportación, atlas mundial, validación, NFTR, NFR1, catálogo de
eventos, modelos NFCT, smoke del mundo y smoke de Quick Race. Todos los resultados grandes se
guardan bajo `NFSMW_PORT_WORK_ROOT`; el repositorio conserva únicamente los
lectores y convertidores.

## Compilar en Windows sin dejar basura fuera del proyecto

El flujo host usa las herramientas de Visual Studio que ya están instaladas;
no descarga ni instala dependencias. Todos los builds, cachés y logs se guardan
en una sola carpeta desechable. Se puede cambiar con `NFSMW_PORT_WORK_ROOT`,
pero por defecto queda en `D:\Pryectos PSVITA\.nfsmw-work`:

```powershell
$env:NFSMW_PORT_WORK_ROOT = 'D:\Pryectos PSVITA\.nfsmw-work'
python tools\build_host.py --build-name host-debug
```

Con VitaSDK configurado, la variante GPU se prepara con:

```powershell
cmake -S . -B "$env:NFSMW_PORT_WORK_ROOT\vita-gpu" `
  -DBUILD_VITA=ON -DNFSMW_VITA_GPU=ON
```

Esta estación no tiene `VITASDK`, por lo que esa configuración queda para la
compilación ARM y la prueba posterior en Vita3K.

Para borrar todas las salidas generadas:

```powershell
powershell -ExecutionPolicy Bypass -File tools\clean_work.ps1
```

El script de limpieza sólo elimina la carpeta indicada por
`NFSMW_PORT_WORK_ROOT`; el código fuente y los datos del juego quedan fuera de
esa ruta.

## Compilar en Ubuntu/WSL2

Las salidas de WSL también se mantienen dentro de la carpeta desechable del
proyecto. Define estas variables una vez antes de ejecutar los comandos:

```bash
export NFSMW_PORT_WORK_ROOT="/mnt/d/Pryectos PSVITA/.nfsmw-work"
export HOST_BUILD="$NFSMW_PORT_WORK_ROOT/host-wsl"
export VITA_BUILD="$NFSMW_PORT_WORK_ROOT/vita"
export PACKAGE_ROOT="$NFSMW_PORT_WORK_ROOT/vita-package"
export PROBE_ROOT="$NFSMW_PORT_WORK_ROOT/frontend-probe"
mkdir -p "$PROBE_ROOT"
```

```bash
export VITASDK="/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/vitasdk"
export PATH="$VITASDK/bin:$PATH"

cmake -S . -B "$HOST_BUILD" -DCMAKE_BUILD_TYPE=Release
cmake --build "$HOST_BUILD" --parallel 2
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
  -B "$VITA_BUILD" \
  -DBUILD_VITA=ON \
  -DVITASDK="$VITASDK" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release

cmake --build "$VITA_BUILD" --parallel 2
```

El resultado será:

```text
$VITA_BUILD/eboot.bin
```

También se puede generar el VPK y la carpeta externa `nfsmw/` desde CMake.
Configura la ruta de la instalación una sola vez:

```bash
cmake -S "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/nfsmw_psvita" \
  -B "$VITA_BUILD" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DNFSMW_GAME_ROOT="/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition" \
  -DNFSMW_PACKAGE_ROOT="$PACKAGE_ROOT" \
  -DNFSMW_COPY_MODE=minimal

cmake --build "$VITA_BUILD" \
  --target nfsmw_vita_package \
  --parallel 2
```

El objetivo crea:

```text
$PACKAGE_ROOT/nfsmw_vita_visual_test.vpk
$PACKAGE_ROOT/nfsmw/GLOBAL/GLOBALA.BUN
$PACKAGE_ROOT/nfsmw/GLOBAL/GLOBALB.BUN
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
cmake --build "$HOST_BUILD" \
  --target nfsmw_tpk_probe \
  --parallel 2

"$HOST_BUILD/nfsmw_tpk_probe" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/FRONTEND/PLATFORMS/PlatformCrib.BIN" \
  unused \
  > "$PROBE_ROOT/PlatformCrib.geometry.txt"
```

## Inspeccionar el frontend real

`FRONTEND/FrontB.lzc` es un archivo JDLZ. La sonda host lo descomprime y lista
los nombres FNG que aparecen en el paquete, sin modificar la instalación
original:

```bash
cmake --build "$HOST_BUILD" --target nfsmw_frontend_probe --parallel 2

"$HOST_BUILD/nfsmw_frontend_probe" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/FRONTEND/FrontB.lzc" \
  "$PROBE_ROOT/FrontB.decompressed.bin"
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
  -B "$HOST_BUILD" \
  -DCMAKE_BUILD_TYPE=Release

cmake --build "$HOST_BUILD" \
  --target nfsmw_frontend_extract \
  --parallel 2

"$HOST_BUILD/nfsmw_frontend_extract" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/FRONTEND/FrontB.lzc" \
  MainMenu.fng \
  "$PROBE_ROOT/MainMenu.fng"
```

El archivo extraído se usa para analizar el formato FEng; no se modifica el
`FrontB.lzc` original.

Para inspeccionar la estructura del FNG extraído:

```bash
cmake --build "$HOST_BUILD" \
  --target nfsmw_fng_probe \
  --parallel 2

"$HOST_BUILD/nfsmw_fng_probe" \
  "$PROBE_ROOT/MainMenu.fng"
```

Esta prueba identifica el encabezado FEng, las secciones `TypS`, `Res`,
`RsNm`/`RsRq` y los recursos originales usados por el menú.

Para analizar los objetos serializados del menú:

```bash
cmake --build "$HOST_BUILD" \
  --target nfsmw_fng_objects_probe \
  --parallel 2

"$HOST_BUILD/nfsmw_fng_objects_probe" \
  "$PROBE_ROOT/MainMenu.fng" \
  > "$PROBE_ROOT/MainMenu.objects.txt"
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
cmake --build "$HOST_BUILD" \
  --target nfsmw_fng_message_probe \
  --parallel 2

"$HOST_BUILD/nfsmw_fng_message_probe" \
  "$PROBE_ROOT/MainMenu.fng" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/LANGUAGES/English.bin"
```

Para compilar el nuevo `eboot.bin` desde Ubuntu:

```bash
export VITASDK="/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/vitasdk"
export PROJECT="/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/nfsmw_psvita"

cmake -S "$PROJECT" \
  -B "$VITA_BUILD" \
  -DBUILD_VITA=ON \
  -DVITASDK="$VITASDK" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release

cmake --build "$VITA_BUILD" \
  --target eboot.bin-self \
  --parallel 2
```

El archivo generado queda en:

```text
$VITA_BUILD/eboot.bin
```

El empaquetador `tools/package_vita.sh` crea el VPK y la carpeta externa
`nfsmw/` en el mismo directorio. Por defecto copia los recursos necesarios
para el frontend y la primera escena 3D:

```bash
chmod +x tools/package_vita.sh
tools/package_vita.sh \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition" \
  "$VITA_BUILD" \
  "$PACKAGE_ROOT"
```

El resultado será:

```text
$PACKAGE_ROOT/nfsmw_vita_visual_test.vpk
$PACKAGE_ROOT/nfsmw/GLOBAL/GLOBALA.BUN
$PACKAGE_ROOT/nfsmw/GLOBAL/GLOBALB.BUN
$PACKAGE_ROOT/nfsmw/LANGUAGES/English.bin
$PACKAGE_ROOT/nfsmw/LANGUAGES/Spanish.bin
$PACKAGE_ROOT/nfsmw/FRONTEND/FrontB.lzc
$PACKAGE_ROOT/nfsmw/FRONTEND/PLATFORMS/PlatformCrib.BIN
$PACKAGE_ROOT/nfsmw/CARS/BMWM3GTRE46/GEOMETRY.BIN
$PACKAGE_ROOT/nfsmw/language.cfg
```

Para preparar además la primera base de datos de conducción con los recursos
originales de Rockport, usa el modo `drive`. Los tres archivos grandes siguen
fuera del VPK y quedan listos para el adaptador de sectores, que los convertirá
gradualmente al formato acotado `NFWI/NFWT` usado por `WorldRuntime`:

```bash
NFSMW_COPY_MODE=drive tools/package_vita.sh \
  "/ruta/a/Need for Speed Most Wanted" \
  "$VITA_BUILD" \
  "$PACKAGE_ROOT"
```

Este modo añade `TRACKS/L2RA.BUN`, `TRACKS/STREAML2RA.BUN` y
`TRACKS/L2RA/TrackMaps.bin` a `ux0:/data/nfsmw/` sin copiar la instalación de
PC al repositorio ni cargarla completa en memoria.

Cuando ya exista el resultado de `original_world_export.py`, se puede incluir
el pack preparado junto a esos datos grandes sin meterlo en el VPK:

```bash
NFSMW_COPY_MODE=drive \
NFSMW_WORLD_PACK_ROOT="$NFSMW_PORT_WORK_ROOT/original-export/stream-world-v1-standalone" \
NFSMW_WORLD_TEXTURE_ROOT="$NFSMW_PORT_WORK_ROOT/original-export/world-textures-v4-compressed-standalone" \
NFSMW_PLAYER_VEHICLE_ROOT="$NFSMW_PORT_WORK_ROOT/original-export/player-bmw-candidate/BMWM3GTRE46" \
NFSMW_EVENT_CATALOG_ROOT="$NFSMW_PORT_WORK_ROOT/original-export/stream-world-v3-textured-standalone" \
tools/package_vita.sh \
  "/ruta/a/Need for Speed Most Wanted" \
  "$VITA_BUILD" \
  "$PACKAGE_ROOT"
```

El empaquetador copia `world.nfi`, `world.nfp` y los informes opcionales a
`$PACKAGE_ROOT/nfsmw/WORLD/`. Si se define `NFSMW_WORLD_TEXTURE_ROOT`, también
copia `textures.nfi`, `textures.nft` y sus manifiestos a
`$PACKAGE_ROOT/nfsmw/WORLD/TEXTURES/`; el runtime Vita podrá abrir ambos
recursos desde la misma raíz. Si el pack contiene `traffic.nft`, también lo
copia a `WORLD/`. Si contiene `first.nfr`, copia también la ruta de carrera;
si contiene `TRAFFIC`, copia sus modelos `NFCT/NFAW` y atlas RGBA; `DriveScreen`
activa tráfico y carrera derivados de las carreteras, anima las ruedas cuando
la metadata está disponible y dibuja los modelos originales cuando están
disponibles. `NFSMW_PLAYER_VEHICLE_ROOT` copia opcionalmente el BMW convertido
a `WORLD/PLAYER/BMWM3GTRE46`. `NFSMW_EVENT_CATALOG_ROOT` copia `events.nfe`,
los sidecars opcionales `events.nfb`/`events.nfp`, `event-barriers.json` y su
informe a `WORLD/`, junto con `EVENTS/*.nfr` cuando existen, activando la
progresión de eventos y la telemetría de barreras verificadas.
`NFSMW_POLICE_ROOT` copia opcionalmente
`COPMIDSIZE` a `WORLD/POLICE`; la persecución carga ese modelo con rueda
animada y vuelve al dibujo procedural si el pack no existe.

Para preparar el rival visual desde la instalación original, el mismo
conversor reutilizado por tráfico acepta `MUSTANGGT` y deja todo bajo el árbol
de trabajo:

```powershell
python tools\original_traffic_pack.py `
  "$env:NFSMW_GAME_ROOT" `
  "$env:NFSMW_PORT_WORK_ROOT\opponent-models" `
  --models MUSTANGGT SUPRA SLR
```

Coloca o empaqueta el directorio resultante como
`WORLD/OPPONENTS/`. Si faltan los registros de pintura de carrera en los BUN
sueltos, el conversor usa una muestra de color determinista por modelo y lo
deja anotado en `car.json`; la geometría y las ruedas siguen siendo originales.
También lee los offsets y el radio de rodadura `ecar` de
`GLOBAL/attributes.bin` para alinear NFAW con el juego original y marca en
`car.json` si tuvo que usar el fallback provisional.

El mismo conversor reconoce la nomenclatura `DAMAGE0_*` del coche policial
original y prepara el modelo de persecución:

```powershell
python tools\original_traffic_pack.py `
  "$env:NFSMW_GAME_ROOT" `
  "$env:NFSMW_PORT_WORK_ROOT\police-models" `
  --models COPMIDSIZE --lod C
```

Coloca el resultado como `WORLD/POLICE/COPMIDSIZE/`. El estado de persecución
permanece separado del pack visual, y el runtime conserva su fallback
procedural si el directorio no está disponible.

El paso de carretera se puede ejecutar de forma independiente sobre un pack
ya exportado:

```powershell
python tools\original_road_graph.py `
  "$env:NFSMW_PORT_WORK_ROOT\original-export\stream-world-v3-textured-standalone" `
  "$env:NFSMW_PORT_WORK_ROOT\original-export\stream-world-v3-textured-standalone\traffic.nft"
```

El resultado es un NFTR v1 con presupuesto fijo; el grafo es una aproximación
espacial reproducible y deja pendientes los metadatos de policía y las
posiciones específicas de cada evento.

La ruta de carrera se puede fabricar desde ese mismo grafo:

```powershell
python tools\original_race_route.py `
  "$env:NFSMW_PORT_WORK_ROOT\original-export\stream-world-v3-textured-standalone\traffic.nft" `
  "$env:NFSMW_PORT_WORK_ROOT\original-export\stream-world-v3-textured-standalone\first.nfr"
```

`first.nfr` usa el formato NFR1 v3 validado por `RaceRoute`; sus gates son
espaciales y reproducibles. La cadena de eventos se genera desde la instalación
original con:

```powershell
python tools\original_event_catalog.py `
  "$env:NFSMW_GAME_ROOT" `
  "$env:NFSMW_PORT_WORK_ROOT\original-export\stream-world-v3-textured-standalone\events.nfe"
```

El resultado `events.nfe` valida los seis identificadores encontrados en
`GLOBAL/gameplay.bin`. El conversor lee las exportaciones VPAK acotadas de la
clase `gameplay`; `events.nfp` serializa hasta ocho `PresetRide` por evento y
los perfiles verificables (`DifficultyLevel`, `SkillLevel`,
`MinimumAIPerformance` y los parámetros de catch-up) de cada oponente sin
copiar el vault. El runtime aplica ese ajuste individual en la parrilla y
mantiene compatibilidad con sidecars NFP1/v1 y v2. El informe `events.json` conserva
además el offset y el perfil de texto cercano que se pudo verificar, y esos
metadatos alimentan la semilla estable de la selección de ruta. Si se
proporciona el NFTR, el mismo comando genera `EVENTS/<id>.nfr` para cada evento;
el runtime mantiene la progresión y genera además `events.nfb` con referencias
`BARRIER_SPLINE_*` acotadas por evento. `EventBarrierRuntime` convierte esas
referencias en posiciones de ruta reproducibles y el renderer dibuja las
barreras activas con telemetría explícita. Si se proporciona `--barrier-map`,
el sidecar NFB1/v2 conserva fracciones de ruta verificadas por un conversor de
instancias; las entradas que no tengan mapa mantienen el fallback provisional.
El mapa usa un JSON pequeño como `{"events":{"16.1.0":{"230":0.18}}}` y se
activa con `--barrier-map ruta.json`. Para obtener esas fracciones desde las
instancias exportadas, `tools/original_barrier_map.py` recibe un binding
explícito `evento → spline → índice` y rechaza candidatos que queden fuera de
la distancia máxima de la ruta; no adivina asociaciones privadas.

El smoke acepta el atlas como segundo argumento, el grafo NFTR como tercero,
la ruta NFR1 como cuarto, el directorio NFCT del jugador como quinto y el
catálogo NFE1 como sexto.
Con la vecindad del primer tile del pack completo texturizado, la validación
host cargó 28 materiales desde NFTP, no tuvo fallos de lectura y rasterizó
30.747 píxeles.
Esto comprueba la ruta UV → material → textura → rasterizador sin hacer que una
textura faltante invalide el mundo.

La integración de aplicación se puede probar con el objetivo
`nfsmw_drive_screen_smoke`, que usa `DriveScreen` y `DriveScene` en lugar de
un lector paralelo:

```powershell
$world = "$env:NFSMW_PORT_WORK_ROOT\original-export\stream-world-v3-textured-standalone"
$textures = "$env:NFSMW_PORT_WORK_ROOT\original-export\world-textures-v4-compressed-standalone"
$traffic = "$world\traffic.nft"
$race = "$world\first.nfr"
$player = "$env:NFSMW_PORT_WORK_ROOT\original-export\player-bmw-candidate\BMWM3GTRE46"
$events = "$world\events.nfe"
& "$env:NFSMW_PORT_WORK_ROOT\host-events\nfsmw_drive_screen_smoke.exe" $world $textures $traffic $race $player $events
```

La prueba abre la celda con carretera, avanza un frame fijo y confirma que el
framebuffer recibe geometría. También imprime `DriveFrameTelemetry`, con
tiles, bytes residentes, tráfico activo, texturas y el efecto del presupuesto
LRU de 16 MiB, además de distancia y gates de carrera; con `first.nfr` avanza
60 frames para verificar el movimiento. También informa el evento actual y el
oponente desbloqueado. En una carrera informa el progreso, velocidad y
recuperaciones del rival. En un evento de persecución también informa las
unidades policiales, el heat, el estado (`Searching`, `Engaged`, `Busted` o
`Escaped`) y los triángulos de sus sirenas. La misma telemetría se registra
cada 60 frames en Vita.

Para generar una carpeta externa con todos los archivos de datos de la
instalación, excluyendo el ejecutable y las DLL de Windows, se puede usar:

```bash
NFSMW_COPY_MODE=all tools/package_vita.sh \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition" \
  "$VITA_BUILD" \
  "$NFSMW_PORT_WORK_ROOT/vita-package-full"
```

Después de instalar el VPK, copia el contenido de la carpeta `nfsmw/` a
`ux0:/data/nfsmw/` mediante VitaShell. El VPK no contiene los BUN/BIN grandes;
el ejecutable los lee mediante `sceIoOpen` desde el almacenamiento externo.

Para una prueba rápida también se puede empaquetar `GLOBALA.BUN` y
`GLOBALB.BUN` bajo `app0:/data/GLOBAL/`; el resolvedor externo seguirá teniendo
prioridad cuando ambos existan:

```bash
mkdir -p "$PACKAGE_ROOT"
cp "$VITA_BUILD/eboot.bin" "$PACKAGE_ROOT/eboot.bin"
cd "$PACKAGE_ROOT"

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
"$HOST_BUILD/nfsmw_asset_probe" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition"

"$HOST_BUILD/nfsmw_jdlz_test" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GlobalB.lzc"

"$HOST_BUILD/nfsmw_bchunk_scan" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALA.BUN" \
  out/globala.index.txt

"$HOST_BUILD/nfsmw_resource_index" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALB.BUN" \
  out/globalb.resources.index.txt

"$HOST_BUILD/nfsmw_resource_read" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALB.BUN" \
  "Global\\GlobalTextures.tpk" 0 64

"$HOST_BUILD/nfsmw_stream_cache_test" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALB.BUN" \
  "Global\\GlobalTextures.tpk" 0 64 1048576

"$HOST_BUILD/nfsmw_tpk_probe" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/GLOBAL/GLOBALB.BUN" \
  "Global\\GlobalTextures.tpk"

"$HOST_BUILD/nfsmw_tpk_probe" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/CARS/911GT2/GEOMETRY.BIN" \
  "GEOMETRY.BIN"

"$HOST_BUILD/nfsmw_huff_test" \
  "/mnt/d/Users/holaj/Downloads/proyecto para need for speed most wnated psvita/Need For Speed Most Wanted Black Edition/CARS/911GT2/PREVINYL.BIN" \
  "Vehicles\\Cars\\MW\\911GT2\\911GT2_precompvinyls.tpk" 0x78 \
  out/911gt2-vinyl-huff.bin

"$HOST_BUILD/nfsmw_texture_format_test"
```

El `.vpk` no forma parte de esta primera etapa. Primero validaremos los
formatos y luego añadiremos el streamer, la capa gráfica y el bucle de juego.

## Inventario privado de los recursos originales

La instalación de PC se mantiene fuera de Git. Para generar un inventario
reproducible con tamaños, categorías y SHA-256, usa una carpeta de trabajo
desechable dentro de `D:\Pryectos PSVITA`:

```powershell
$env:NFSMW_PORT_WORK_ROOT = 'D:\Pryectos PSVITA\.nfsmw-work'
python tools\index_original.py `
  'D:\Pryectos PSVITA\Need for Speed Most Wanted' `
  --output "$env:NFSMW_PORT_WORK_ROOT\original-index\manifest.json"
```

El indexador sólo lee el directorio original; no copia ni transforma sus
archivos. El manifiesto privado sirve para escoger geometría, texturas,
frontend, idioma y sectores antes de preparar un pack para Vita.

Para comprobar que la edición instalada usa el cargador de `FrontB.lzc` y que
`MainMenu.fng` se puede leer desde los bloques JDLZ internos:

```powershell
$env:NFSMW_GAME_ROOT = 'D:\Pryectos PSVITA\Need for Speed Most Wanted'
& "$env:NFSMW_PORT_WORK_ROOT\host-debug\nfsmw_original_frontend_probe.exe"
```

La validación actual produce `MainMenu.fng` con 58 objetos, 21 imágenes, 96
estados y 256 rutas, y decodifica `MW_LOGO` y `BASEPOLY` por nombre desde los
BUN globales. El archivo de salida de la sonda queda en
`$env:NFSMW_PORT_WORK_ROOT\original-index\frontend-probe-final.txt`.
