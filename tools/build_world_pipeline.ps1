param(
    [string]$GameRoot = $env:NFSMW_GAME_ROOT,
    [string]$WorkRoot = $env:NFSMW_PORT_WORK_ROOT,
    [string]$BuildName = 'host-debug',
    [int]$MaxInstances = 0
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
$exportRoot = Join-Path $workRoot 'original-export\stream-world-v1'
$indexPath = Join-Path $indexRoot 'stream-world-index.json'
$indexer = Join-Path $buildRoot 'nfsmw_original_world_index.exe'
$packProbe = Join-Path $buildRoot 'nfsmw_world_pack_probe.exe'
$runtimeSmoke = Join-Path $buildRoot 'nfsmw_original_world_runtime_smoke.exe'
$exporter = Join-Path $PSScriptRoot 'original_world_export.py'

foreach ($required in @($stream, $indexer, $packProbe, $runtimeSmoke, $exporter)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "Falta el componente del pipeline: $required"
    }
}

New-Item -ItemType Directory -Force $indexRoot | Out-Null
New-Item -ItemType Directory -Force $exportRoot | Out-Null

function Invoke-Checked {
    param([string]$File, [string[]]$Arguments)
    & $File @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Falló $File (exit $LASTEXITCODE)"
    }
}

Write-Host "[1/4] Indexando STREAML2RA.BUN"
Invoke-Checked $indexer @($stream, $indexPath)

Write-Host "[2/4] Convirtiendo geometría a NFWI/NFWT"
$exportArguments = @($exporter, $gameRoot, $exportRoot)
if ($MaxInstances -gt 0) {
    $exportArguments += @('--max-instances', $MaxInstances.ToString())
}
Invoke-Checked 'python' $exportArguments
if (-not (Test-Path -LiteralPath (Join-Path $exportRoot 'world-materials.json') -PathType Leaf)) {
    throw "El conversor no produjo world-materials.json en $exportRoot"
}

Write-Host "[3/4] Validando el pack espacial"
Invoke-Checked $packProbe @($exportRoot)

Write-Host "[4/4] Validando WorldRuntime y rasterizador host"
Invoke-Checked $runtimeSmoke @($exportRoot)

Write-Host "Pipeline completado."
Write-Host "Índice: $indexPath"
Write-Host "Pack:   $exportRoot"
