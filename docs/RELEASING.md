# Releases y paquetes Vita

El versionamiento del port usa SemVer en `VERSION` y en `CMakeLists.txt`. Cada
release se guarda fuera del repositorio, bajo
`D:\Pryectos PSVITA\.nfsmw-work\releases\v<versión>`. El VPK contiene el
ejecutable y el SFO; los recursos del juego y los packs grandes quedan en la
carpeta externa `nfsmw/`.

Para preparar sólo un manifiesto revisable en una máquina sin VitaSDK:

```powershell
$env:NFSMW_PORT_WORK_ROOT = 'D:\Pryectos PSVITA\.nfsmw-work'
powershell -ExecutionPolicy Bypass -File tools\release_vita.ps1 -ManifestOnly
```

El manifiesto registra la versión, el commit, las rutas esperadas y las
dependencias. No descarga SDK ni recursos.

Cuando VitaSDK esté configurado, el mismo flujo configura CMake, compila el
target Vita y ejecuta `tools/package_vita.sh`:

```powershell
$env:VITASDK = 'D:\DevTools\vitasdk'
$env:NFSMW_GAME_ROOT = 'D:\Pryectos PSVITA\Need for Speed Most Wanted'
$env:NFSMW_COPY_MODE = 'drive'
powershell -ExecutionPolicy Bypass -File tools\release_vita.ps1
```

Para reutilizar un `eboot.bin` ya compilado se puede pasar `-SkipBuild`. Si
falta VitaSDK, bash o una herramienta de empaquetado, el script se detiene con
un error explícito y no instala nada. El modo real exige un árbol limpio; sólo
se puede saltar esa protección con `-AllowDirty` de forma consciente.

Los commits nuevos usan Conventional Commits con descripción en español:
`feat:` para capacidad nueva, `fix:` para corrección, `docs:` para
documentación, `test:` para validación y `chore:` para mantenimiento o release.
