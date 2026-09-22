# Arquitectura del port

La copia original tenía casi toda la aplicación Vita en dos archivos grandes:
`src/vita/main.cpp` y `src/vita/vita_io.cpp`. La reorganización conserva las
funciones y los formatos existentes, pero establece límites claros para poder
probar cada parte en el host antes de llevarla a Vita3K.

```text
src/app/          ciclo de vida, entrada y navegación de pantallas
src/assets/       BUN/BIN, FNG, TPK, fuentes, idiomas y texturas
src/render/       escena del frontend, geometría, materiales y rasterizador
src/platform/     archivos y logging; una implementación host y otra Vita
src/world/        residencia incremental de sectores independiente del formato
src/drive/        física de vehículo y rutas de carrera portables
src/core/         descompresores y formatos portables ya existentes
```

Las interfaces públicas siguen en `include/nfsmw/` agrupadas por subsistema.
`include/nfsmw/vita_io.hpp` permanece como una cabecera de compatibilidad para
las herramientas que todavía usan el nombre antiguo; el código nuevo importa
`nfsmw/assets/resources.hpp`.

## Comparación de alcance

La referencia de Karl sigue teniendo más código de juego conectado: física,
tráfico, carreras, colisiones y su ruta GXM/vita2d. Esta copia ya supera su
organización de recursos y la cobertura portable del pipeline: conserva los
lectores BUN/BIN/TPK/FNG originales, separa plataforma de dominio, valida el
pack espacial antes de asignar memoria, tiene pruebas host para cada frontera y
ofrece `WorldScene`/`DriveScene` para unir streaming, texturas y conducción sin
depender del SDK. La ventaja buscada aquí es que cada avance del port pueda
probarse y sustituirse por backend sin romper las pantallas existentes. La
integración pendiente para alcanzar una superioridad completa es conectar esas
fachadas a la pantalla Vita y subir la cola al backend Vita medido en Vita3K.

## Qué se aprovechó del repositorio de referencia

El repositorio `NFSMW-Vita-v0.01` aporta una dirección útil para el futuro
renderer del mundo: culling por clúster, límites de memoria por frame, orden de
materiales, depth testing y streaming de sectores. Esta copia integra primero
las partes que se pueden verificar sin depender del SDK ni de una consola:

- `TriangleBudget` cuenta triángulos a partir de índices y corta el trabajo
  antes de exceder el presupuesto del frame.
- `software_rasterizer` descarta coordenadas no finitas y triángulos fuera de
  pantalla, interpola UV y aplica depth testing con una política estable.
- El lector de archivos está detrás de `nfsmw::platform`, así los parsers y el
  renderer no incluyen cabeceras de Vita.
- La escena y los materiales ya están separados del ciclo de aplicación, por
  lo que el mismo código de recursos se puede ejecutar en host y Vita.
- `RenderQueue` ordena opacos por material y transparentes de atrás hacia
  delante usando almacenamiento proporcionado por el llamador; el backend
  futuro puede consumir la misma cola sin cambiar los loaders.
- `TextureCache` aplica residencia LRU con prioridad y límite de bytes; el
  callback puede crear una textura Vita o un buffer de diagnóstico en host.
- `TileStream` conserva una ventana de sectores, libera los que quedan fuera
  del radio y limita las cargas por actualización. Acepta BUN/BIN o un pack de
  tiles mediante callbacks, sin imponer el formato privado `world.nfi/nfp` de
  la referencia.
- `world/tile_pack` valida y lee el formato `NFWI/NFWT` de la referencia sin
  cargar el pack completo. Comprueba orden espacial, offsets contiguos, límites
  de triángulos, coordenadas, UV y tamaño antes de entregar un payload al
  streaming; `load_tile_pack` y `unload_tile_pack` lo conectan directamente a
  `TileStream`.
- `world_projection` mantiene la perspectiva positiva en Z, recorta el plano
  cercano y conserva UV/depth antes de convertir a pantalla. Es la frontera
  entre la geometría del mundo y cualquier backend de dibujo.
- `sphere_visible` permite descartar clústeres completos con una prueba
  conservadora de frustum antes de recorrer sus triángulos, la misma clase de
  reducción de trabajo que usa `drive_renderer.c`.
- `WorldRenderer` compone esas piezas: descarta tiles fuera del frustum, recorta
  cada triángulo contra near/far, traduce el depth positivo del mundo a la
  convención del rasterizador y limita el trabajo a un presupuesto explícito.
  El callback de materiales permite consultar `TextureCache` sin que el
  renderer conozca TPK, vita2d o la propiedad de los píxeles. `RenderBackend`
  separa el último submit: el host usa el rasterizador de software y Vita puede
  consumir los mismos `RenderPrimitive` desde GXM/vita2d. `submit_batch` añade
  una ruta opcional para enviar spans contiguos del mismo material y textura,
  evitando una reserva GPU por triángulo.
- `WorldRuntime` es la fachada de integración: abre/cierra el pack, mantiene
  la vida útil de los payloads y expone sólo `update` y `render` a la capa de
  aplicación. Los arrays de slots y de cola siguen siendo del llamador para
  elegir explícitamente la memoria de Vita.
- `WorldTexturePack` lee el atlas NFTP por ID y `WorldTextureCache` comparte el
  presupuesto LRU con el renderer. `WorldScene` compone ambos con el runtime
  geométrico, y `DriveScene` añade conducción, carrera y tráfico sin duplicar
  callbacks ni ownership de memoria.
- `drive/vehicle_simulation` reproduce la integración de conducción de la
  referencia con límites explícitos, subpasos fijos, aceleración, frenado,
  nitro, giro y grip. Sólo depende de un callback de suelo, por lo que puede
  consultar la geometría residente sin conocer `TilePack`.
- `drive/race_route` valida NFR1 antes de usarlo, calcula longitudes acumuladas
  y ofrece muestreo/gates con arrays proporcionados por la aplicación. Una ruta
  corrupta no puede sobrescribir memoria ni avanzar una carrera inválida.
- `drive/race_runtime` es la unión pequeña y comprobable entre ruta, vehículo y
  suelo. Expone estados de carrera y progreso de gates, pero recibe el callback
  de colisión desde fuera; así la pantalla de conducción puede cambiar el
  proveedor de mundo sin reescribir la física.
- `drive/race_opponent_runtime` mantiene un rival por ruta en estado fijo. Usa
  los parámetros `opponent_start`/`opponent_lateral` de NFR1, anticipa curvas
  con muestras limitadas, cede al jugador y revierte brevemente el vehículo
  cuando detecta que su desplazamiento real quedó atascado. Después de cada
  paso proyecta la posición corregida sobre una ventana orientada de la ruta,
  de modo que una pared no regala progreso ni cambia una rama de ida/vuelta.
  Acepta una configuración por evento mediante `set_config`; el catch-up de
  origen se aplica como asistencia limitada y nunca puede superar el tope del
  controlador. No modifica `RaceRuntime`, por lo que carrera, tráfico y
  persecución conservan sus presupuestos independientes.
- `drive/race_opponent_grid` compone hasta ocho `RaceOpponentRuntime` sin
  memoria dinámica. Lee la lista de presets y los perfiles de tuning del
  evento, conserva el primero como rival principal y coloca los siguientes en
  carriles y distancias acotadas. Cada controlador repite de una a ocho
  vueltas cerradas según `EventDescriptor::laps`. `DriveScreen` actualiza y
  dibuja cada estado con el mismo modelo y presupuesto; NFP1/v3 puede
  evolucionar sin cambiar el lector NFE1 ni el controlador de un rival.
- `drive/event_catalog` lee el formato NFE1 generado desde los identificadores
  presentes en `GLOBAL/gameplay.bin`. Valida rutas relativas, tipos, vueltas,
  desbloqueos y límites antes de exponer descriptores a la aplicación; las
  rutas NFR1 por evento viven bajo `WORLD/EVENTS` y siguen siendo datos
  externos al ejecutable.
- `tools/original_event_catalog.py` conserva en `events.json` el offset y el
  perfil/modo textual que rodean cada identificador verificado. La semilla de
  ruta usa esa procedencia para mantener eventos reproducibles sin acoplar el
  runtime al layout privado de `gameplay.bin`. Además valida exportaciones VPAK
  acotadas y escribe `events.nfp` v3 con hasta ocho perfiles `PresetRide`,
  dificultad, habilidad y catch-up por oponente que puede consumir el runtime.
  Los catálogos v1/v2 siguen siendo válidos; la parrilla aplica el perfil
  correspondiente a cada controlador sin cambiar NFE1; `NumLaps` se limita a
  ocho vueltas al generar el descriptor. El sidecar `events.nfb`
  lleva hasta 32 referencias `BARRIER_SPLINE_*` por evento y
  `EventBarrierCatalog` las valida de forma opcional. `EventBarrierRuntime`
  las ordena y muestrea sobre la ruta. NFB1/v2 puede aportar una fracción
  exacta por spline desde un conversor de instancias; los IDs sin fracción
  conservan el fallback provisional sin acoplarlo a la física.
- `drive/career_runtime` mantiene la cadena de eventos en estado fijo: evento
  actual, intentos, victorias y máscara de completados. Permite reintentos sin
  perder progreso y sólo desbloquea el siguiente evento cuando el anterior se
  gana; no depende del renderer ni de un formato de guardado concreto.
- `drive/career_store` separa la persistencia de esa simulación: escribe dos
  ranuras NFS1 de tamaño fijo con secuencia y CRC32, valida alias y límites al
  leer, conserva la ranura anterior si la última escritura queda corrupta y
  rechaza escribir cuando encuentra un slot inválido para no ocultar evidencia.
  Los 20 bytes reservados del registro contienen cinco mejores tiempos en
  milisegundos; `record_time` sólo reemplaza un récord por uno menor y vuelve a
  pasar por la misma escritura alterna. `DriveScreen` deriva la carpeta
  hermana `save`, restaura la progresión validada al abrir un catálogo y la
  persiste al completar un evento. `RaceRuntime` acumula el tiempo de carrera
  con pasos válidos; la pantalla lo convierte en milisegundos y conserva el
  mejor registro junto con la progresión.
  La ruta se crea mediante la frontera de plataforma, de modo que el mismo
  formato puede usarse en host y Vita3K/Vita sin introducir asignaciones
  dinámicas ni importar partidas del PC.
- `drive/traffic_graph` lee el grafo NFTR que usa la referencia, comprueba que
  cada enlace continúa en el extremo correcto y expone muestreo de carriles con
  almacenamiento del llamador. El simulador de NPC podrá sustituirse sin tocar
  el lector, la residencia de tiles o el backend de dibujo.
- `drive/traffic_simulation` mantiene agentes NPC en arrays proporcionados por
  la aplicación. Tiene spawn explícito, streaming lógico por enlaces, control
  con look-ahead acotado, separación longitudinal, spawn determinista alrededor
  del jugador y despawn por distancia.
- `drive/pursuit_runtime` comparte `TrafficGraph`, `VehicleSimulator` y
  `vehicle_contact` con el tráfico, pero conserva su propio estado de heat,
  aparición, bust y escape. Sus `PoliceUnit` viven en un array proporcionado
  por la aplicación y todos los límites de búsqueda, saltos y unidades son
  fijos para que un evento de persecución no cambie el presupuesto de memoria.
- `tools/original_traffic_pack.py` reconoce también la nomenclatura de daño de
  `COPMIDSIZE`, selecciona un nivel acotado de carrocería, luces y ruedas y
  genera el mismo NFCT/NFAW que usan tráfico y rivales. `DriveScreen` lo carga
  desde `WORLD/POLICE/COPMIDSIZE`, anima las ruedas y conserva las siluetas
  procedurales si el recurso opcional no está instalado.
- `drive/traffic_vehicle` carga los paquetes NFCT/NFAW y sus atlas RGBA desde
  memoria proporcionada por la aplicación. `DriveScreen` puede dibujar dos
  modelos originales (`TRAF4DSEDA` y `TRAFTAXI`) con el mismo `RenderBackend`,
  dejando el billboard como fallback si el pack opcional no está instalado.
  El loader rechaza geometría no finita o fuera de rango antes de tocar la
  cola de render; el spawn de tráfico prioriza la mitad frontal de la cámara
  sin perder el fallback determinista del grafo. Si existe `car.nfa`, también
  valida y conserva pivotes, piezas y radio de rueda; `DriveScreen` acumula el
  giro por agente y transforma esas piezas sin tocar la física. El conversor
  toma los cuatro offsets y el radio de rodadura `ecar` de
  `GLOBAL/attributes.bin` cuando están disponibles y conserva una marca
  explícita de fallback si debe usar pivotes provisionales.
- La misma fachada carga opcionalmente el BMW del jugador desde
  `WORLD/PLAYER/BMWM3GTRE46`. El conversor recupera su `VINYLS.BIN` y compone
  la pintura plateada cuando falta el material dinámico; la pantalla reutiliza
  NFCT/NFAW, anima ruedas, gira el eje delantero y mantiene las lámparas de
  freno dentro de un batch fijo.
- `drive/vehicle_contact` separa la respuesta de colisión del integrador. Usa
  cuatro combinaciones de dos círculos por vehículo, corrige penetración,
  aplica impulso simétrico y registra daño en cuatro cuadrantes; el callback de
  suelo sigue siendo la única dependencia del mundo.
- `drive/drive_runtime` es la frontera de la pantalla de conducción: actualiza
  residencia, suelo, free-roam/carrera y tráfico en orden determinista y
  devuelve un estado de frame único. Su render delega en `WorldRuntime`, por lo
  que un backend GXM/vita2d puede añadirse sin duplicar la simulación.
- `WorldRuntime` mantiene ocho referencias de suelo en memoria fija. Las
  invalida cuando cambia la residencia de tiles y las verifica antes de usar;
  así la física y el tráfico suelen resolver el mismo tramo sin escanear todos
  los triángulos en cada consulta.
- `WorldRuntime::sweep_contact` comparte la geometría residente con la
  conducción sin exponer `TilePack` a `DriveRuntime`: descarta superficies con
  normal vertical, obtiene una sección 2D de cada pared y limita el barrido a
  8.192 candidatos y 24 m. `DriveRuntime` aplica dos círculos laterales y uno
  central, desliza sobre la normal y sincroniza el avance de `RaceRuntime`.
- `WorldRuntime::segment_contact` hace la prueba 3D de dos caras que necesita
  la cámara chase; `DriveScreen` acorta el segmento con un margen fijo cuando
  encuentra una pared, de modo que cámara y vehículo consultan la misma
  residencia sin duplicar geometría.
- `render/world_map` dibuja segmentos y marcadores sobre `RasterTarget` con
  clipping Liang-Barsky y buffers del llamador. Puede recibir datos de NFTR o
  NFR1 desde una capa de aplicación y conservar el mismo backend portable del
  mundo; sus topes de segmentos y marcadores mantienen el coste por frame
  acotado.

`nfsmw::app::DriveScreen` conecta ahora esta composición con Quick Race, el
catálogo de eventos opcional y los eventos de persecución. En
Vita resuelve `WORLD/world.nfi`, el atlas opcional, `WORLD/traffic.nft` y
`WORLD/first.nfr`, además de `WORLD/TRAFFIC/*/car.nfc` y `car.rgba` cuando
existen. Si encuentra `WORLD/events.nfe`, inicia el primer evento desbloqueado,
selecciona su ruta relativa y expone `complete_event` para confirmar victoria o
reintento sin mezclar la progresión con la física. Selecciona una celda con
carretera para el arranque,
traduce `SceCtrlData` a `VehicleInput` y actualiza y dibuja el mundo en el
framebuffer. Sus pools son estáticos y acotados; `open_at` permite probar la
misma integración con un pack generado desde el host. `TrafficGraph` conserva
como máximo 65.536 segmentos y `TrafficSimulation` crea hasta ocho agentes
deterministas cuando el grafo opcional está disponible. Si `first.nfr` es
válido, `DriveScene` inicia `RaceRuntime` y conserva free roam como fallback.
Cuando el descriptor activo es `EventKind::Pursuit`, inicia el controlador
policial sobre el mismo NFTR, actualiza sus unidades después de la física del
jugador y las dibuja con el backend seleccionado. `pursuit_active()` y los
campos `pursuit_*` de `DriveFrameTelemetry` permiten conectar después sirenas,
bloqueos y HUD sin reescribir `DriveScene`.
En los demás eventos con una ruta NFR1, inicia `RaceOpponentRuntime` en el
mismo punto de composición; el rival se actualiza después del jugador y carga
el modelo opcional elegido por oponente bajo `WORLD/OPPONENTS/` con el mismo
lector NFCT/NFAW que el tráfico. Si falta el pack, el fallback rojo/amarillo
comparte el límite de batches con policía y tráfico.
`app/drive_hud` dibuja una capa independiente con velocidad, nitro, tráfico,
progreso de carrera y mini mapa de la ruta; puede reemplazarse por el atlas
original sin tocar el mundo ni la física.
`DriveFrameTelemetry` conserva por frame el estado de simulación, la carrera,
la progresión de eventos, el tráfico activo, la residencia de tiles/texturas, los triángulos enviados y
los aciertos/fallos de caché, el rival y los agentes visibles en el retrovisor; la aplicación lo registra cada 60 frames para
medir Vita3K con la misma instrumentación que el smoke host.

La ruta Vita de GPU ya tiene un adaptador opcional en
`src/platform/vita/render_backend.cpp`. `VitaRenderBackend` consume la misma
cola `RenderBackend`, mantiene una caché fija de 32 texturas, agrupa lotes de
64 triángulos, configura filtrado lineal y repetición de sampler, y traduce el
depth reciprocal del renderer portable. El ejecutable
lo activa con `NFSMW_VITA_GPU=ON`. `DriveScreen` envía el HUD como overlay RGBA
después de la cola 3D, con el mismo retículo de diagnóstico del smoke host; si
`vita2d_init_advanced` falla, la pantalla conserva el renderer de software. La
compilación ARM y la medición en Vita3K siguen pendientes porque esta estación
no tiene VitaSDK configurado.

## Integración con la instalación PC real

La instalación de trabajo se inspecciona sin copiarla al repositorio. El
manifiesto privado generado por `tools/index_original.py` registra 1.395
archivos y 3.185.035.323 bytes, con categorías separadas para frontend,
geometría de coches, BUN globales, mapas de pista, películas y audio.

La edición instalada no usa un único JDLZ exterior para `FRONTEND/FrontB.lzc`:
contiene 148 miembros JDLZ dentro de un contenedor jerárquico. `AssetStore`
detecta ambos layouts, descomprime cada miembro en un búfer acotado y reconstruye
los FNG directamente. La sonda contra los datos del usuario ya obtiene
`MainMenu.fng` y `RapSheetLogin.fng` con 58 objetos, 21 imágenes, 96 estados y
256 rutas de receptores.

Los BUN globales de esta edición también tienen un manifiesto simbólico
(`DEFAULT`) en lugar de una ruta. El índice conserva ese identificador como
fallback seguro, y el decodificador RGBA acepta filas de hasta 16 KiB; por eso
`GLOBALA.BUN` entrega `MW_LOGO` (2048x512, 4 MiB) y `BasePoly` sin cargar el
paquete completo. `read_global_texture_named` busca por nombre en todos los
BPACK y deja los índices históricos como fallback, de modo que `GLOBALB` puede
cambiar su orden sin romper el renderer. `NFSMW_GAME_ROOT` permite repetir
estas comprobaciones en host contra la instalación externa.

El empaquetador conserva los datos comerciales fuera del VPK. `minimal` prepara
el frontend y el coche del menú; `drive` añade `TRACKS/L2RA.BUN`,
`TRACKS/STREAML2RA.BUN` y `TRACKS/L2RA/TrackMaps.bin` para la futura conversión
de sectores al formato `NFWI/NFWT`. Así el adaptador de pista puede avanzar por
rangos y presupuesto de memoria, mientras `WorldRuntime` y la simulación siguen
siendo independientes del formato privado de la referencia.

El cargador de geometría del frontend reconoce también la variante de raíz
`STREAML2RA` (`0x80134001` en sus variantes compacta y extendida, con marcador
`0x80134008`) y los strides de vértice 24/36/44/60 usados por sus plantillas.
Esto permite probar una raíz extraída con el mismo renderer del menú mientras
el conversor de tiles se termina, sin cambiar el formato de las pantallas
existentes.

### Índice del mundo real

`tools/original_world_index.cpp` es la primera frontera propia entre ese BUN y
el streamer. Lee el archivo por ventanas, valida los encabezados
`0x80134000`, y para cada raíz registra el nombre, objetos, bloques de
geometría, descriptores `0x134B02`, vértices y triángulos. En el mismo recorrido
reconoce las 947 secciones `0x80034100` que contienen las transformaciones de
instancias (`0x34103`), sin cargar el BUN completo ni copiarlo al repositorio.

La ejecución contra la instalación disponible produjo un índice privado en
`NFSMW_PORT_WORK_ROOT\original-index\stream-world-index.json` con 1.675 raíces
en dos variantes de encabezado, 9.981 objetos, 2.304.584 vértices, 1.224.339
triángulos base, 28.525 registros de información y 77.783 instancias. El
recuento de instancias incluye las variantes de la edición instalada y queda
separado de los triángulos de plantilla; las 1.509 claves de objeto únicas
quedan asociadas a sus nombres para resolver LOD. `tools/original_world_export.py`
ya transforma esas referencias a `NFWI/NFWT`, y `WorldRuntime` las valida y
rasteriza en host con la misma cola acotada que recibirá el backend Vita. El
pack conserva colores diagnósticos mientras se integra la búsqueda de
materiales TPK, sin copiar el `world.json` generado por Karl. Las instancias
`TRACKBARRIERPLAYER`, `TRACKBARRIERTRAFFIC` y `TRACKBARRIERLOCKED` se escriben
en `event-barriers.json` con el mismo origen espacial del pack; así el catálogo
de eventos puede resolverlas sin mezclar geometría dinámica con los tiles
residentes.

`tools/original_barrier_map.py` es el adaptador host para la última frontera:
recibe bindings explícitos entre una instancia del manifiesto y un
`BARRIER_SPLINE_*`, calcula la fracción sobre la ruta NFR1 y rechaza una
distancia fuera del umbral. El runtime sólo recibe el sidecar NFB1/v2 ya
validado.

## Builds reproducibles y desechables

En Windows, `tools/build_host.py` usa el compilador y CMake ya presentes en el
equipo, configura el host, compila y ejecuta CTest en una sola operación. No
instala paquetes. El directorio de trabajo se controla con
`NFSMW_PORT_WORK_ROOT` y por defecto es `D:\Pryectos PSVITA\.nfsmw-work`, de
modo que una limpieza completa sólo requiere:

```powershell
$env:NFSMW_PORT_WORK_ROOT = 'D:\Pryectos PSVITA\.nfsmw-work'
python tools\build_host.py --build-name host-debug
powershell -ExecutionPolicy Bypass -File tools\clean_work.ps1
```

## Verificación local

Desde Windows, con el repositorio en `D:\Pryectos PSVITA\nfspmw-psvita`:

```powershell
python tools\build_host.py --build-name host-debug
```

La prueba `render_pipeline` comprueba el límite de triángulos, el descarte de
geometría degenerada implícito en el rasterizador, la escritura de color y que
un triángulo más lejano no sobrescriba uno cercano. Los recursos comerciales
siguen siendo externos y no se copian al repositorio.

## Próximas piezas recomendadas

1. Conectar `WorldScene` a la pantalla de conducción Vita, aportando los pools
   de slots, cola y texturas desde memoria estática o un allocator de Vita.
2. Compilar `NFSMW_VITA_GPU=ON` con VitaSDK, corregir cualquier diferencia de
   matrices/depth de la versión instalada y medir CPU, memoria de textura y
   tiempo de frame en Vita3K.
3. Repartir `WorldTextureCache.prepare` y las lecturas de `TileStream` entre
   frames o un worker de I/O, conservando los presupuestos y el orden de
   actualización determinista.
4. Completar los marcadores de policía, puertas y checkpoints específicos de
   cada evento; el catálogo NFE1 y la progresión de carrera ya están conectados
   al ciclo de conducción con pruebas host.
