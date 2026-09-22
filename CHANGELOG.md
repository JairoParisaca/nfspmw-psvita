# Historial de cambios

Este proyecto usa versionamiento semántico. Las versiones `0.x` indican que la
API y los formatos del port todavía pueden evolucionar; cada cambio de formato
mantiene un lector compatible o incrementa la versión del sidecar.

## 0.3.1 — 2026-09-22

- El empaquetador copia `event-barriers.json` a `WORLD/` cuando el manifiesto
  está disponible junto al catálogo de eventos.
- Añadido `tools/release_vita.ps1` para generar manifiestos reproducibles o
  compilar y empaquetar el VPK cuando VitaSDK está disponible.

## 0.3.0 — 2026-09-22

- Añadido `tools/original_barrier_map.py`, que convierte bindings explícitos de
  instancias espaciales a fracciones NFB1/v2 y valida su distancia contra la
  ruta NFR1.
- Cada registro de `event-barriers.json` conserva un índice estable para que
  el binding sea reproducible.

## 0.2.0 — 2026-09-22

- Añadido NFB1/v2 para fracciones espaciales exactas por `BARRIER_SPLINE_*`,
  con fallback provisional para entradas sin conversión.
- Añadida la telemetría de mapeo de barreras y pruebas de lectura v1/v2.
- Separadas del pack estático las barreras dinámicas del mundo
  (`TRACKBARRIERPLAYER`, `TRACKBARRIERTRAFFIC` y `TRACKBARRIERLOCKED`) en
  `event-barriers.json`.
- Conservados los perfiles de rivales, las parrillas de hasta ocho coches y
  las carreras de varias vueltas provenientes del análisis del juego original.

## Criterio de versionamiento

- `MAJOR`: cambio incompatible en la API o en un formato sin lector anterior.
- `MINOR`: capacidad nueva compatible, como un sidecar versionado o una nueva
  fuente de recursos.
- `PATCH`: corrección compatible sin cambio de contrato.
