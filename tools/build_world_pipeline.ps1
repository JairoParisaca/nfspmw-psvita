param(
    [string]$GameRoot = $env:NFSMW_GAME_ROOT,
    [string]$WorkRoot = $env:NFSMW_PORT_WORK_ROOT,
    [string]$BuildName = 'host-debug',
    [int]$MaxInstances = 0,
    [switch]$Textured
)

if ([string]::IsNullOrWhiteSpace($WorkRoot)) {
    $WorkRoot = 'D:\Pryectos PSVITA\.nfsmw-work'
}
if ([string]::IsNullOrWhiteSpace($GameRoot)) {
    throw 'Define NFSMW_GAME_ROOT o pasa -GameRoot con la instalación original.'
}

$gameRoot = [System.IO.Path]::GetFullPath($GameRoot)
$workRoot = [System.IO.Path]::GetFullPath($WorkRoot)
$buildRoot = Join-Path $workRoot $BuildName
$stream = Join-Path $gameRoot 'TRACKS\STREAML2RA.BUN'
$indexRoot = Join-Path $workRoot 'original-index'
$exportVariant = if ($MaxInstances -gt 0) { "smoke-$MaxInstances" } else { 'standalone' }
$exportName = if ($Textured) {
    "stream-world-v3-textured-$exportVariant"
} else {
    "stream-world-v1-$exportVariant"
}
$exportRoot = Join-Path $workRoot ("original-export\$exportName")
$textureRoot = Join-Path $workRoot ("original-export\world-textures-v4-compressed-$exportVariant")
$trafficGraph = Join-Path $exportRoot 'traffic.nft'
$raceRoute = Join-Path $exportRoot 'first.nfr'
$eventCatalog = Join-Path $exportRoot 'events.nfe'
$eventProfile = Join-Path $exportRoot 'events.nfp'
$trafficModels = Join-Path $exportRoot 'TRAFFIC'
$indexPath = Join-Path $indexRoot 'stream-world-index.json'
$indexer = Join-Path $buildRoot 'nfsmw_original_world_index.exe'
$packProbe = Join-Path $buildRoot 'nfsmw_world_pack_probe.exe'
$runtimeSmoke = Join-Path $buildRoot 'nfsmw_original_world_runtime_smoke.exe'
$exporter = Join-Path $PSScriptRoot 'original_world_export.py'
$texturePacker = Join-Path $PSScriptRoot 'original_world_texture_pack.py'
$roadGraphTool = Join-Path $PSScriptRoot 'original_road_graph.py'
$raceRouteTool = Join-Path $PSScriptRoot 'original_race_route.py'
$eventCatalogTool = Join-Path $PSScriptRoot 'original_event_catalog.py'
$trafficModelTool = Join-Path $PSScriptRoot 'original_traffic_pack.py'
$driveSmoke = Join-Path $buildRoot 'nfsmw_drive_screen_smoke.exe'
$totalSteps = if ($Textured) { 10 } else { 9 }

foreach ($required in @($stream, $indexer, $packProbe, $runtimeSmoke, $exporter,
                         $driveSmoke, $roadGraphTool, $raceRouteTool,
                         $eventCatalogTool,
                         $trafficModelTool)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Falta el componente del pipeline: $required"
    }
}

New-Item -ItemType Directory -Force $indexRoot | Out-Null
New-Item -ItemType Directory -Force $exportRoot | Out-Null

function Invoke-Checked {
    param([string]$File, [string[]]$Arguments)
    try {
        & $File @Arguments
    } catch {
        throw "No se pudo ejecutar ${File}: $($_.Exception.Message)"
    }
    if ($LASTEXITCODE -ne 0) {
        throw "Falló $File (exit $LASTEXITCODE)"
    }
}

Write-Host "[1/$totalSteps] Indexando STREAML2RA.BUN"
Invoke-Checked $indexer @($stream, $indexPath)

Write-Host "[2/$totalSteps] Convirtiendo geometría a NFWI/NFWT"
$exportArguments = @($exporter, $gameRoot, $exportRoot)
if ($MaxInstances -gt 0) {
    $exportArguments += @('--max-instances', $MaxInstances.ToString())
}
if ($Textured) {
    $exportArguments += '--textured'
}
Invoke-Checked 'python' $exportArguments
if (-not (Test-Path -LiteralPath (Join-Path $exportRoot 'world-materials.json') -PathType Leaf)) {
    throw "El conversor no produjo world-materials.json en $exportRoot"
}
if (-not (Test-Path -LiteralPath (Join-Path $exportRoot 'event-barriers.json') -PathType Leaf)) {
    throw "El conversor no produjo event-barriers.json en $exportRoot"
}

if ($Textured) {
    if (-not (Test-Path -LiteralPath $texturePacker -PathType Leaf)) {
        throw "Falta el extractor de texturas: $texturePacker"
    }
    Write-Host "[3/$totalSteps] Extrayendo el atlas NFTP por hash de material"
    New-Item -ItemType Directory -Force $textureRoot | Out-Null
    Invoke-Checked 'python' @($texturePacker, $gameRoot, $textureRoot,
        '--materials', (Join-Path $exportRoot 'world-materials.json'), '--raw128')
    if (-not (Test-Path -LiteralPath (Join-Path $textureRoot 'textures.nfi') -PathType Leaf)) {
        throw "El extractor no produjo textures.nfi en $textureRoot"
    }
}

$packStep = "[$(if ($Textured) { 4 } else { 3 })/$totalSteps]"
Write-Host "$packStep Validando el pack espacial"
Invoke-Checked $packProbe @($exportRoot)

$graphStep = "[$(if ($Textured) { 5 } else { 4 })/$totalSteps]"
Write-Host "$graphStep Derivando la red NFTR desde las carreteras originales"
Invoke-Checked 'python' @($roadGraphTool, $exportRoot, $trafficGraph)

$raceStep = "[$(if ($Textured) { 6 } else { 5 })/$totalSteps]"
Write-Host "$raceStep Derivando la ruta NFR1 desde la red NFTR"
Invoke-Checked 'python' @($raceRouteTool, $trafficGraph, $raceRoute)

$eventStep = "[$(if ($Textured) { 7 } else { 6 })/$totalSteps]"
Write-Host "$eventStep Catalogando la cadena de eventos de gameplay.bin"
Invoke-Checked 'python' @($eventCatalogTool, $gameRoot, $eventCatalog,
    '--traffic-graph', $trafficGraph, '--routes-root', $exportRoot)
if (-not (Test-Path -LiteralPath $eventProfile -PathType Leaf)) {
    throw "El catalogador no produjo el sidecar de perfiles: $eventProfile"
}

$trafficStep = if ($Textured) { 8 } else { 7 }
Write-Host "[$trafficStep/$totalSteps] Preparando modelos originales de tráfico NFCT"
New-Item -ItemType Directory -Force $trafficModels | Out-Null
Invoke-Checked 'python' @($trafficModelTool, $gameRoot, $trafficModels)

$smokeStep = "[$(if ($Textured) { 9 } else { 8 })/$totalSteps]"
Write-Host "$smokeStep Validando WorldRuntime y rasterizador host"
$smokeArguments = @($exportRoot)
if ($Textured) {
    $smokeArguments += $textureRoot
}
Invoke-Checked $runtimeSmoke $smokeArguments

$driveStep = "[$(if ($Textured) { 10 } else { 9 })/$totalSteps]"
Write-Host "$driveStep Validando Quick Race, HUD, tráfico y ruta"
$driveArguments = @($exportRoot)
if ($Textured) {
    $driveArguments += $textureRoot
} else {
    # Keep the positional CLI stable when the optional NFTP atlas is absent.
    $driveArguments += ''
}
$driveArguments += @($trafficGraph, $raceRoute, $eventCatalog)
Invoke-Checked $driveSmoke $driveArguments

Write-Host "Pipeline completado."
Write-Host "Índice: $indexPath"
Write-Host "Pack:   $exportRoot"
if ($Textured) {
    Write-Host "Texturas: $textureRoot"
}
Write-Host "Tráfico:  $trafficGraph"
Write-Host "Carrera:  $raceRoute"
Write-Host "Eventos:  $eventCatalog"
