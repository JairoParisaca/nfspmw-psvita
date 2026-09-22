param(
    [string]$GameRoot = $env:NFSMW_GAME_ROOT,
    [string]$WorkRoot = $(if ($env:NFSMW_PORT_WORK_ROOT) {
        $env:NFSMW_PORT_WORK_ROOT
    } else {
        'D:\Pryectos PSVITA\.nfsmw-work'
    }),
    [switch]$ManifestOnly,
    [switch]$SkipBuild,
    [switch]$AllowDirty
)

$ErrorActionPreference = 'Stop'
$sourceRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$version = (Get-Content (Join-Path $sourceRoot 'VERSION') -Raw).Trim()
if ($version -notmatch '^\d+\.\d+\.\d+$') {
    throw "VERSION no contiene SemVer estable: $version"
}

$workRoot = [IO.Path]::GetFullPath($WorkRoot)
$allowedRoot = 'D:\Pryectos PSVITA'
if (-not $workRoot.StartsWith($allowedRoot, [StringComparison]::OrdinalIgnoreCase)) {
    throw "WorkRoot debe estar dentro de $allowedRoot"
}

$releaseRoot = Join-Path $workRoot ("releases\v$version")
$buildRoot = Join-Path $releaseRoot 'vita-build'
$packageRoot = Join-Path $releaseRoot 'package'
$manifestPath = Join-Path $releaseRoot 'release.json'
$commit = (& git -C $sourceRoot rev-parse --short HEAD).Trim()
$dirty = [bool](& git -C $sourceRoot status --porcelain)

New-Item -ItemType Directory -Force $releaseRoot | Out-Null

if ($ManifestOnly) {
    $manifest = [ordered]@{
        schema = 'nfsmw-vita-release/v1'
        version = $version
        git_commit = $commit
        dirty_worktree = $dirty
        mode = 'manifest-only'
        vpk = (Join-Path $packageRoot 'nfsmw-psvita.vpk')
        external_data = (Join-Path $packageRoot 'nfsmw')
        prerequisites = @(
            'VITASDK con vita-mksfoex y vita-pack-vpk',
            'CMake con el toolchain de VitaSDK',
            'la copia legal del juego mediante NFSMW_GAME_ROOT'
        )
        next_command = "powershell -ExecutionPolicy Bypass -File tools\release_vita.ps1 -GameRoot `"$GameRoot`" -SkipBuild"
    }
    $manifest | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 $manifestPath
    Write-Host "Manifiesto de release: $manifestPath"
    if ($dirty) {
        Write-Warning 'El árbol tiene cambios sin commit; el VPK no debe publicarse todavía.'
    }
    exit 0
}

if ($dirty -and -not $AllowDirty) {
    throw 'El árbol tiene cambios sin commit. Publica sólo una revisión etiquetada o usa -AllowDirty de forma explícita.'
}

if ([string]::IsNullOrWhiteSpace($GameRoot)) {
    throw 'Pasa -GameRoot o define NFSMW_GAME_ROOT.'
}
$gameRoot = [IO.Path]::GetFullPath($GameRoot)
if (-not (Test-Path -LiteralPath $gameRoot -PathType Container)) {
    throw "No existe la instalación del juego: $gameRoot"
}
if ([string]::IsNullOrWhiteSpace($env:VITASDK)) {
    throw 'VITASDK no está definido. No se descargará ningún SDK; instala/configura VitaSDK y repite.'
}
$vitaBin = Join-Path $env:VITASDK 'bin'
foreach ($tool in @('vita-mksfoex', 'vita-pack-vpk')) {
    $candidate = Join-Path $vitaBin $tool
    if (-not (Test-Path -LiteralPath $candidate -PathType Leaf)) {
        throw "Falta $candidate. No se descargará ninguna dependencia."
    }
}
$bash = Get-Command bash -ErrorAction SilentlyContinue
if ($null -eq $bash) {
    throw 'El empaquetador usa tools/package_vita.sh y requiere bash; instala/configura bash junto a VitaSDK y repite.'
}

if (-not $SkipBuild) {
    $cmake = Get-Command cmake -ErrorAction SilentlyContinue
    if ($null -eq $cmake) {
        throw 'No se encontró cmake en PATH.'
    }
    $toolchain = Join-Path $env:VITASDK 'share\vita.cmake'
    if (-not (Test-Path -LiteralPath $toolchain -PathType Leaf)) {
        throw "No se encontró el toolchain de VitaSDK: $toolchain"
    }
    & $cmake.Source -S $sourceRoot -B $buildRoot -G Ninja `
        "-DCMAKE_TOOLCHAIN_FILE=$toolchain" `
        '-DBUILD_VITA=ON' '-DCMAKE_BUILD_TYPE=Release'
    if ($LASTEXITCODE -ne 0) { throw 'Falló la configuración CMake de Vita.' }
    & $cmake.Source --build $buildRoot --parallel 4
    if ($LASTEXITCODE -ne 0) { throw 'Falló la compilación del VPK.' }
}

$env:NFSMW_PORT_WORK_ROOT = $workRoot
$env:NFSMW_COPY_MODE = if ($env:NFSMW_COPY_MODE) { $env:NFSMW_COPY_MODE } else { 'minimal' }
$packageScript = Join-Path $sourceRoot 'tools\package_vita.sh'
& $bash.Source $packageScript $gameRoot $buildRoot $packageRoot
if ($LASTEXITCODE -ne 0) { throw 'Falló la preparación del paquete Vita.' }

$vpk = Join-Path $packageRoot 'nfsmw-psvita.vpk'
if (-not (Test-Path -LiteralPath $vpk -PathType Leaf)) {
    throw "El empaquetador no produjo el VPK: $vpk"
}
$manifest = [ordered]@{
    schema = 'nfsmw-vita-release/v1'
    version = $version
    git_commit = $commit
    dirty_worktree = $dirty
    mode = 'vpk-and-external-data'
    vpk = $vpk
    external_data = (Join-Path $packageRoot 'nfsmw')
    copy_mode = $env:NFSMW_COPY_MODE
}
$manifest | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 $manifestPath
Write-Host "Release VPK: $vpk"
Write-Host "Datos externos: $($manifest.external_data)"
Write-Host "Manifiesto: $manifestPath"
