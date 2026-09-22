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

La ejecución sobre la instalación local generó 4.633 tiles y un pack de
193.742.248 bytes. Conserva 53.102 instancias deduplicadas, 4.317.619
triángulos transformados y 334.735 triángulos de carretera para consultas de
suelo. El exportador dejó 24.675 instancias sin resolver porque no existe una
plantilla estática segura para ellas; se registran en `world-export.json` en
lugar de inventar geometría.

También genera `world-materials.json` con 9.826 mallas disponibles (8.587 se
usan en el pack) y sus índices de textura. El pack sigue usando colores
diagnósticos, pero la manifestación separada deja lista la unión con
TPK/`TextureCache` sin volver a recorrer el BUN.

`nfsmw_original_world_runtime_smoke` abre ese pack con `WorldRuntime`, recorre
los 4.633 tiles, comprueba límites y finitud, carga la primera vecindad y
rasteriza una vista real. La última validación produjo 4.369 triángulos de
entrada, 4.341 en cola, 849 dibujados y 21.767 píxeles no vacíos.

`tools/build_world_pipeline.ps1` reúne el indexador, el conversor, el probe y
el smoke en una sola orden. `-MaxInstances` permite fabricar un pack pequeño
para iterar rápidamente sin cambiar el formato final.

El conversor debe abortar ante índices fuera de rango, mallas con stride
desconocido, coordenadas no finitas, celdas que superen el presupuesto o packs
mayores de 512 MiB. Esos límites mantienen el streaming escalable en Vita3K.

### 4. Render del mundo y materiales

- Alimentar `WorldRuntime` con el pack producido y conservar `TileStream` como
  dueño de la residencia. La ruta host ya está validada; queda conectarla a la
  pantalla Vita y al ciclo de cámara de conducción.
- Conectar el callback de materiales a `TextureCache` y a las texturas TPK
  reales; si una textura no está disponible, usar el color de diagnóstico sin
  romper la geometría.
- Integrar culling por esfera, clipping near/far y `TriangleBudget` antes de
  enviar la cola al backend.
- Medir el backend GXM/vita2d en Vita3K antes de declararlo terminado.

### 5. Conducción, carrera y tráfico

- Conectar `DriveRuntime` al suelo del tile y reutilizar la caché de
  superficies para física y tráfico.
- Resolver rutas NFTR/NFR1, puertas, checkpoints y HUD con el mismo ciclo de
  actualización fijo.
- Añadir colisiones y tráfico de forma incremental, manteniendo pruebas host
  para cada frontera.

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
portable y una ruta Vita medible. Cuando la fase 3 genere un pack válido, la
ventaja será funcional además de arquitectónica.
