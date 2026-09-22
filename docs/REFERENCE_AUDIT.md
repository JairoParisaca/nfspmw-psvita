# Auditoría del port de referencia

Este documento registra qué se tomó como referencia de
`D:\\Pryectos PSVITA\\NFSMW-Vita-v0.01` y qué quedó implementado en este
repositorio. El port no copia código ni activos privados de Karl: los
conversores leen la instalación original indicada por el usuario y generan
salidas desechables bajo `NFSMW_PORT_WORK_ROOT`.

| Área observada en Karl | Estado en `nfspmw-psvita` | Evidencia |
| --- | --- | --- |
| `first_race.c`: rival con recuperación y proyección sobre la ruta | Integrado con estado fijo, reversa limitada, cesión al jugador y proyección orientada después de cada paso | `drive/race_opponent_runtime`, `drive/race_route::project` |
| `prepare_first_race.py`: preparación limitada a un oponente | Superado con `RaceOpponentGridRuntime`: conserva hasta ocho presets del evento, actualiza cada estado y mantiene un presupuesto fijo de memoria | `drive/race_opponent_grid`, `DriveScreen`, `tests/render_tests.cpp` |
| `prepare_first_race.py`: rechazo de eventos con más de una vuelta | El conversor conserva `NumLaps` (1–8) y cada controlador reinicia la ruta cerrada al completar una vuelta, sin memoria dinámica | `tools/original_event_catalog.py`, `drive/race_opponent_runtime`, `tests/render_tests.cpp` |
| perfiles `gameplay`: `PresetRide`, dificultad, habilidad y catch-up | Extraídos directamente de las exportaciones VPAK acotadas y publicados en `events.nfp` v3; el runtime valida y aplica el ajuste de cada rival en una parrilla de hasta ocho entradas, con lectores v1/v2 como fallback | `tools/original_event_catalog.py`, `drive/event_catalog`, `drive/opponent_profile`, `drive/race_opponent_grid`, `DriveScreen` |
| `prepare_opponent.py`, `prepare_bull.py`, `prepare_ronnie.py` | Generalizado a un conversor NFCT/NFAW sin Pillow para Mustang, Supra y SLR; selección por oponente y fallback procedural | `tools/original_traffic_pack.py`, `DriveScreen` |
| `prepare_event_barriers.py`: referencias `BARRIER_SPLINE_*` sin mapeo espacial | Conserva hasta 32 IDs y sus flags por evento en un sidecar NFB1, los convierte en marcadores de ruta reproducibles y expone su estado provisional al render; el mapeo a instancias originales aún queda separado | `tools/original_event_catalog.py`, `drive/event_barrier_catalog`, `drive/event_barrier_runtime`, `DriveScreen` |
| tráfico y modelos con NFAW | Integrado para dos modelos de tráfico y los rivales; el conversor alinea pivotes y radio de rodadura con `ecar` de `GLOBAL/attributes.bin` y conserva un fallback explícito cuando esa tabla falta | `tools/original_traffic_pack.py`, `drive/traffic_vehicle`, `DriveScreen` |
| policía procedural y persecución | Persecución con heat, contacto, escape y bust; ahora puede cargar el `COPMIDSIZE` original convertido con ruedas animadas y conserva el fallback procedural | `drive/pursuit_runtime`, `tools/original_traffic_pack.py`, `render_police` |
| guardado de carrera en dos ranuras | Añadido como módulo independiente e integrado en `DriveScreen`: registros NFS1 de tamaño fijo, secuencia, CRC32, cinco mejores tiempos por evento medidos por `RaceRuntime`, creación de directorios en la frontera de plataforma, recuperación de la ranura anterior y rechazo de escrituras sobre slots inválidos | `drive/career_store`, `drive/career_runtime`, `drive/race_runtime`, `DriveScreen`, `test_career_store` |
| streaming y colisión de cámara | Streaming residente, consulta de suelo compartida y cámara que acorta el segmento ante paredes | `world/world_runtime`, `DriveScreen` |

La comparación deja un frente principal para la siguiente fase: convertir
instancias espaciales de barrera y bloqueos de carretera. La lista de
oponentes, su formación y el tuning individual ya están integrados en NFP1/v3;
el frente restante sigue separado del ciclo fijo, por lo que no requiere
reescribir carrera, tráfico o persecución.

## Validación reproducible

La validación host usada para esta auditoría se mantiene fuera del repositorio:

- CTest: `D:\\Pryectos PSVITA\\.nfsmw-work\\host-rival-final`.
- Catálogo y rutas: `D:\\Pryectos PSVITA\\.nfsmw-work\\event-metadata`.
- Perfiles de evento: `D:\\Pryectos PSVITA\\.nfsmw-work\\event-profile-integration-v3`.
- Modelos rivales: `D:\\Pryectos PSVITA\\.nfsmw-work\\opponent-models`.
- Modelo policial: `D:\\Pryectos PSVITA\\.nfsmw-work\\police-models`.

El build de host y el smoke de `DriveScreen` cargan el catálogo, el sidecar de
barreras, el BMW del jugador y el Mustang rival. La ejecución en Vita3K queda
para cuando exista el entorno VitaSDK/Vita3K configurado; no se descargó ni se
instaló nada fuera de `D:\\Pryectos PSVITA`.
