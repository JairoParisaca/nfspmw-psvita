# Plan de continuación del port

Este plan usa como fuentes locales la instalación de Most Wanted 2005 y el
repositorio `NFSMW-Vita-v0.01`. Los recursos comerciales siguen fuera del
repositorio y los resultados de análisis se escriben bajo
`NFSMW_PORT_WORK_ROOT`.

## Estado de partida

El port propio ya tiene una arquitectura separada por aplicación, recursos,
render, mundo, conducción y plataforma. El otro repositorio aporta una ruta
jugable de Vita con GXM/vita2d, carrera, tráfico y streaming, pero su mundo
preparado depende de `world.json`, `texture-map.json` y packs generados fuera
del código público. La estrategia es rescatar el comportamiento comprobable y
reconstruir la entrada de datos dentro de este port.

## Fases

### 1. Base reproducible y recursos — completada

- Mantener `NFSMW_GAME_ROOT`, `NFSMW_REFERENCE_ROOT` y
  `NFSMW_PORT_WORK_ROOT` como variables de entorno.
- Validar VPAK, JDLZ, BPACK, BUN, TPK, FNG y las geometrías de coches en host.
- Cargar `FrontB.lzc` tanto si es un JDLZ único como si contiene miembros
  JDLZ concatenados.
- Resolver texturas globales por nombre (`MW_LOGO`, `BASEPOLY`, `LOCK`) y no
  por un índice frágil.
- Mantener el rasterizador de software como referencia de diagnóstico y la
  cola `RenderBackend` como frontera para Vita.

### 2. Inventario del mundo real — completada

`nfsmw_original_world_index` recorre `STREAML2RA.BUN` por ventanas y produce
un JSON privado. La copia instalada valida:

- 1.675 raíces `0x80134000` en las dos variantes de encabezado de la edición;
- 9.981 objetos/geométricas y 1.509 claves de objeto únicas;
- 21.437 descriptores, 2.304.584 vértices y 1.224.339 triángulos de plantilla;
- 947 secciones de escena y 77.783 instancias con transformación.

El índice conserva offsets, tamaños, nombres y claves, así que el siguiente
paso puede leer rangos puntuales en vez de cargar el BUN completo.

### 3. Conversor propio a tiles — completada como primera versión

`tools/original_world_export.py` implementa una primera conversión sin
dependencias descargadas:

1. Leer las plantillas `0x134011/0x134012/0x134B02/0x134B01/0x134B03` con
   las alineaciones de la edición instalada y validar strides, índices y
   coordenadas finitas.
2. Leer `0x34102/0x34103`, resolver la clave principal y las claves LOD contra
   el índice de objetos, y deduplicar transformaciones idénticas.
3. Derivar un origen estable desde los límites de las instancias, dejando las
   coordenadas dentro de los límites de Vita sin usar el `world.json` privado.
4. Transformar triángulos, recortarlos por celdas de 128 m, duplicar sólo el
   soporte de suelo que cruce una frontera y clasificar carreteras para las
   consultas de física.
5. Escribir `NFWI/NFWT` versión 2 sin texturas como primer objetivo y validar
   el resultado con `nfsmw_world_pack_probe`; las texturas por material quedan
   como extensión versionada.

Las tres familias de barrera controladas por evento (`TRACKBARRIERPLAYER`,
`TRACKBARRIERTRAFFIC` y `TRACKBARRIERLOCKED`) se conservan como
`event-barriers.json` junto al pack. El archivo contiene sólo transformaciones
espaciales derivadas y queda separado del renderer estático; todavía requiere
el vínculo externo entre cada instancia y su `BARRIER_SPLINE_*` antes de
convertirse en fracción NFB1/v2. `tools/original_barrier_map.py` resuelve esa
frontera cuando el binding está verificado: proyecta el índice de instancia
sobre el NFR1 del evento, valida la distancia y emite el JSON que consume
`original_event_catalog.py --barrier-map`.

La extensión texturizada ya está implementada con `--textured`: escribe
`NFWI` versión 3 y `NFWT` versión 2, conserva UV por triángulo y convierte los
hashes originales a 3.116 IDs compactos aceptados por `TilePackReader`. El
pack completo ocupa 537.052.796 bytes y conserva 7.426.987 fragmentos
espaciales; `WorldRuntime` lo abre y rasteriza con la misma cola acotada.

La ejecución completa sobre la instalación local generó 18.555 tiles y un pack
geométrico estático de 327.809.640 bytes. Conserva 70.726 instancias
deduplicadas, 6.685.936 triángulos estáticos y 636.082 triángulos de carretera
para consultas de suelo. Las 6.952 instancias dinámicas de barrera se escriben
en `event-barriers.json`; el escaneo adicional de grupos recuperó 19.794
mallas y dejó 35 referencias de sonidos, animaciones o sombras omitidas
deliberadamente. Ambos contadores quedan en `world-export.json` sin inventar
geometría.

También genera `world-materials.json` con los nombres, hashes originales e IDs
compactos de textura de esas 19.794 mallas. El pack puede seguir usando
colores diagnósticos cuando una imagen no está disponible; la manifestación
separada evita volver a recorrer el BUN.

`tools/original_world_texture_pack.py` añade el atlas externo NFTP que consume
esos IDs: extrae DXT1/DXT3/DXT5, BGRA y paletas a RGBA8 reducido, limita cada
imagen a 64 o 128 px, intenta tablas comprimidas JDLZ/HUFF con límites y busca
por hash exacto en todos los contenedores del juego. La instalación analizada
entrega 3.090 de 3.116 materiales del mundo (186.386.432 bytes a 128 px); los
26 faltantes quedan registrados para no confundir una ausencia de datos con
una textura válida. `package_vita.sh`
puede copiar este atlas a `nfsmw/WORLD/TEXTURES` mediante
`NFSMW_WORLD_TEXTURE_ROOT`.

`nfsmw_original_world_runtime_smoke` abre ese pack con `WorldRuntime`, recorre
los 18.555 tiles, comprueba límites y finitud, carga la primera vecindad y
rasteriza una vista real. Si recibe la carpeta NFTP como segundo argumento,
también resuelve los materiales del atlas durante el render; la validación del
pack completo produjo 28 aciertos de textura y 30.747 píxeles no vacíos en la
vecindad cargada.

`tools/build_world_pipeline.ps1` reúne el indexador, el conversor, el probe y
el smoke en una sola orden. `-MaxInstances` permite fabricar un pack pequeño
para iterar rápidamente sin cambiar el formato final.

El conversor debe abortar ante índices fuera de rango, mallas con stride
desconocido, coordenadas no finitas, celdas que superen el presupuesto o packs
mayores de 768 MiB. El límite es del archivo externo; `TileStream` mantiene el
presupuesto de memoria por tile separado para Vita3K.

### 4. Render del mundo y materiales

- Alimentar `WorldRuntime` con el pack producido y conservar `TileStream` como
  dueño de la residencia. La ruta host ya está validada; queda conectarla a la
  pantalla Vita y al ciclo de cámara de conducción.
- `WorldScene` ya compone `WorldRuntime` y `WorldTextureCache` con una interfaz
  única `open/update/render/ground`; la app Vita solo debe aportar sus pools de
  memoria y su backend GXM/vita2d.
- `WorldTexturePack` ya lee el atlas NFTP por ID, y `WorldTextureCache` lo
  mantiene bajo un presupuesto LRU compartido con el render. El smoke y el
  probe usan esta misma ruta; queda conectar la instancia a la pantalla Vita
  y al backend GXM/vita2d.
- El culling por esfera, clipping near/far y `TriangleBudget` ya se aplican
  antes de alimentar `RenderQueue`; falta medir su coste en el backend Vita.
- `RenderBackend::submit_batch` ya permite que un adaptador GXM/vita2d consuma
  spans contiguos por material, y `DriveFrameTelemetry` conserva los contadores
  de cada frame para comparar CPU, residencia y caché en Vita3K.
- `src/platform/vita/render_backend.cpp` ya implementa el adaptador opcional
  Vita2D: cachea 32 atlas RGBA, configura sampler lineal/repetible, sube lotes
  de 64 triángulos y convierte el depth reciprocal del renderer portable a Z
  normalizado de GPU. Se activa con
  `NFSMW_VITA_GPU=ON`; si la reserva GXM falla, `DriveScreen` mantiene el
  backend de software. El HUD se rasteriza en un overlay RGBA separado y se
  presenta después de la cola 3D, por lo que la ruta GPU conserva la misma
  información de conducción que el renderer de host. Falta compilarlo con
  VitaSDK y medirlo en Vita3K.

### 5. Conducción, carrera y tráfico

- `DriveScene` ya enlaza `DriveRuntime` con `WorldScene`: el ciclo de
  conducción comparte streaming, consulta de suelo y render texturizado. La
  app solo debe suministrar el mapa de carrera, los agentes y sus pools.
- `nfsmw::app::DriveScreen` ya conecta esa fachada a la aplicación Vita:
  Quick Race abre `WORLD/world.nfi`, selecciona un tile con carretera,
  actualiza el vehículo a 60 Hz y rasteriza el mundo en el framebuffer. Su
  método `open_at` permite validar el mismo ciclo contra los packs generados
  sin copiar datos comerciales al repositorio.
- `DriveRuntime` ya consulta el suelo residente mediante `DriveScene`; falta
  poblar la ruta real y validar superficies durante una conducción completa.
- El contacto con paredes ya usa la geometría mundial residente: `WorldRuntime`
  filtra caras casi verticales, corta su sección a la altura del coche y hace
  un barrido de radio con presupuesto fijo. `DriveRuntime` combina dos
  barridos laterales y uno central, desliza el vehículo por la normal y
  corrige el progreso de carrera cuando el impacto acorta el desplazamiento.
  La prueba host cubre normal, salida de una superposición, parada frontal y
  que las superficies de carretera no se traten como paredes.
- La cámara chase ya comparte una consulta 3D de segmento contra los mismos
  tiles residentes. Usa el impacto más cercano y deja un margen delante de la
  pared, evitando que el punto de vista atraviese edificios o puentes sin
  introducir un segundo mapa de colisión.
- `tools/original_road_graph.py` deriva una red NFTR acotada desde los
  triángulos de carretera exportados del juego original. `DriveScreen` la
  carga de forma opcional y activa agentes deterministas sin copiar el pack
  privado de Karl. `drive/pursuit_runtime` reutiliza esa misma red para
  patrullas de capacidad fija: aparición detrás del jugador, seguimiento con
  `VehicleSimulator`, heat de 1 a 5, contacto, estado `Busted` y escape con
  temporizador independiente. Así el evento de persecución ya tiene un ciclo
  reproducible y no depende de memoria dinámica.
- El conversor compartido también prepara `COPMIDSIZE` con su nomenclatura
  `DAMAGE0_*`, y `DriveScreen` lo carga de forma opcional desde `POLICE` sin
  tocar el estado de persecución; las siluetas procedurales siguen cubriendo
  instalaciones que no hayan generado el pack.
- `tools/original_race_route.py` deriva un `first.nfr` reproducible desde esa
  red. `DriveScreen` inicia `RaceRuntime` cuando el recurso existe, avanza la
  distancia y gates con el mismo suelo residente y conserva free roam si no
  hay ruta válida.
- `drive/race_opponent_runtime` completa el hueco que tenía la carrera frente
  al port de referencia: coloca el rival con los parámetros NFR1, conduce con
  el mismo integrador del jugador, reduce velocidad en curvas, cede cuando el
  jugador está delante y activa una recuperación reversible si se atasca.
  `drive/race_opponent_grid` compone hasta ocho de esos controladores a partir
  de la lista `Opponents` del evento, con posiciones laterales y offsets de
  distancia limitados. `DriveScreen` los inicia para Sprint/Circuit, los dibuja
  con un fallback procedural y expone progreso, velocidad, recuperaciones y
  cantidad activa en la telemetría.
- `tools/original_event_catalog.py` verifica los identificadores de evento de
  `GLOBAL/gameplay.bin`, registra el offset, perfil y modo de texto que rodean
  cada registro y decodifica, con límites, las exportaciones VPAK de la clase
  `gameplay`. Genera `events.nfe`/`events.json` y el sidecar `events.nfp` bajo
  el directorio de trabajo. El sidecar NFP1/v3 conserva hasta ocho `PresetRide`,
  dificultad, habilidad, rendimiento mínimo y parámetros de catch-up por rival
  sin copiar el vault; los lectores v1/v2 se mantienen como fallback y la
  parrilla aplica el ajuste correspondiente a cada controlador. También
  propaga `NumLaps` a NFE1 y repite la ruta cerrada hasta ocho vueltas.
  `drive/event_catalog` valida los registros con límites fijos y carga el
  sidecar sólo cuando está presente; los catálogos NFE1 antiguos siguen siendo
  válidos. `drive/opponent_profile` convierte esos campos de origen en una
  configuración portable y acotada para `RaceOpponentRuntime`, que conserva
  una configuración base cuando no hay perfil.
  `drive/career_runtime` implementa desbloqueos, reintentos, victorias y
  transición al siguiente evento sin cargar el vault completo. `DriveScreen`
  descubre `WORLD/events.nfe` automáticamente, inicia el primer evento y
  expone `complete_event` para confirmar la victoria sin acoplar la progresión
  al renderer. Cuando recibe el NFTR, el generador también escribe una ruta
  NFR1 determinista por evento bajo `WORLD/EVENTS` y un `events.nfb` opcional
  con las referencias `BARRIER_SPLINE_*` verificadas cerca de cada evento. El
  lector conserva esos IDs sin cargarlos en la física. `EventBarrierRuntime`
  crea marcadores de ruta reproducibles y el renderer dibuja una señal acotada
  para las referencias activas. El conversor puede entregar `--barrier-map`
  para escribir NFB1/v2 con fracciones exactas por spline; los registros que
  aún no tengan posición conservan el fallback provisional.
- `CareerStore` cubre la persistencia que el port de referencia resolvía en el
  menú: dos archivos alternos, secuencia monotónica, CRC32, cinco mejores
  tiempos y lectura de respaldo. `DriveScreen` deriva `save` junto al pack,
  restaura sólo estados de menú y guarda la transición con el tiempo medido por
  `RaceRuntime`; `CareerRuntime` sigue siendo el dueño de la progresión para
  que una escritura no pueda alterar la física.
- `app/drive_hud` ya muestra velocidad, nitro, tráfico, progreso y mini mapa
  con primitivas acotadas del framebuffer; queda sustituirlas por las
  texturas/FNTF originales y añadir la navegación de gates de eventos.
- El retrovisor HUD ya proyecta hasta 32 agentes que quedan detrás del jugador
  dentro de 55 m, con marco, horizonte, escala de profundidad y lámparas de
  freno. Se dibuja en el mismo overlay RGBA que usa Vita2D y en el framebuffer
  del host, sin ampliar los pools de geometría.
- `tools/original_traffic_pack.py` convierte la geometría y texturas de
  `CARS/TRAF4DSEDA` y `CARS/TRAFTAXI` de la instalación PC en NFCT/NFAW y
  atlas RGBA desechables. `DriveScreen` carga ambos modelos con memoria fija y
  conserva el billboard cuando el pack no está disponible. El lector valida
  también que las posiciones y UV sean finitas y estén dentro de límites antes
  de entregarlas al proyector; el spawn prefiere carriles delante del jugador
  y mantiene un fallback determinista si el grafo no ofrece uno. La metadata
  NFAW ya expone pivotes y radio de rueda; los ángulos de giro se acumulan por
  agente y se aplican a las piezas de rueda cuando el backend dibuja el modelo,
  sin obligar a cargar metadata cuando no existe. El conversor lee además los
  cuatro `ecar` tire offsets y el radio de rodadura de
  `GLOBAL/attributes.bin` y los escribe en NFAW; si esa tabla no está
  disponible conserva los pivotes provisionales y lo deja marcado en
  `car.json`.
- Resolver los marcadores espaciales de cada evento y añadir bloqueos de
  carretera. `original_traffic_pack.py --models MUSTANGGT SUPRA SLR` prepara
  modelos NFCT/NFAW acotados para RAZOR, RONNIE y BULL; `DriveScreen` elige el
  modelo por oponente desde `WORLD/OPPONENTS/` y conserva el rival procedural
  si falta. El tuning individual de cada miembro de la parrilla y el mapeo de
  barreras a instancias del mundo siguen siendo extensiones separadas.
  `RaceRoute::project`
  usa posición y orientación reales después de cada paso para mantener el
  progreso dentro de la rama correcta cuando el mundo corrige una pared.
- El tráfico NFCT ya añade dos lámparas traseras procedurales cuando el NPC
  frena; las cuatro primitivas reservadas permanecen dentro del batch fijo y
  funcionan con software o Vita2D. La animación de ruedas usa las piezas y
  pivotes NFAW y conserva pruebas host para cada frontera. Queda pendiente
  sustituir esas lámparas por el material original y añadir efectos de daño.
- El mismo conversor ya acepta `BMWM3GTRE46`: incorpora el overlay de
  `VINYLS.BIN` sobre una base plateada para resolver `BMWM3GTRE46_SKIN1` y
  genera un paquete de 3.559 triángulos. `DriveScreen` lo carga opcionalmente
  desde `WORLD/PLAYER/BMWM3GTRE46`, anima las cuatro ruedas y lo dibuja con el
  mismo backend, de modo que el coche del jugador tiene una ruta verificable
  y no depende de una malla privada de Karl.
- `DriveScreen` dibuja cada patrulla con un batch procedural de cuatro
  triángulos como fallback portable; los materiales azul/rojo y la cantidad de
  unidades quedan en `DriveFrameTelemetry`, por lo que Vita3K puede medir el
  coste antes de sustituirlos por modelos policiales originales.

### 6. Validación de Vita3K

Cada fase se acepta sólo si compila en host, pasa CTest y tiene una prueba
manual en Vita3K con los recursos externos. El diagnóstico debe registrar
tiempo de frame, memoria residente, tiles cargados, triángulos enviados y
fallos de textura; así se puede comparar con el port de referencia sin
confundir una pantalla dibujada con un mundo jugable.

## Resultado buscado

El objetivo no es copiar el pack privado de Karl, sino superar su base de
desarrollo en reproducibilidad: datos originales indexados por rango, formatos
validados, conversión propia, streaming con presupuestos explícitos, renderer
portable y una ruta Vita medible. La geometría, UV, materiales, cachés y
fachadas de mundo/conducción ya están validadas en host; la ventaja pendiente
es llevar esa misma composición a la pantalla Vita y medirla en Vita3K.
