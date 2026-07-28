# Análisis del selector de idioma de PC

El archivo `Idioma Español N4SMW.exe` del RAR de RoderRodriguezXD es un
selector para Windows. Es un ejecutable VB6 que escribe la selección en el
registro de Windows; no contiene una tabla de textos, fuentes, vídeos ni
recursos que deban copiarse al port. Por eso no se ejecuta en Vita.

La instalación limpia del juego ya contiene `LANGUAGES/Spanish.bin`. El port
usa ese mismo archivo y reemplaza el registro por:

```text
ux0:/data/nfsmw/language.cfg
```

El archivo contiene un identificador por línea, por ejemplo `Spanish`. La
pantalla de opciones guarda allí el idioma elegido y vuelve a cargar la tabla
de textos y las métricas de fuente. El empaquetador genera `Spanish` por
defecto en paquetes nuevos.

Los vídeos de la instalación limpia están separados por nombre de idioma en
la carpeta `MOVIES`, pero esta copia sólo trae los VP6 ingleses. El port los
convierte a AVI/MPEG-4 durante el empaquetado; si no existe un vídeo español,
se usa el vídeo inglés como fallback, mientras que los textos del menú sí
pueden aparecer en español.
