param(
    [switch]$WhatIf
)

$defaultRoot = 'D:\Pryectos PSVITA\.nfsmw-work'
$workRoot = if ($env:NFSMW_PORT_WORK_ROOT) {
    [System.IO.Path]::GetFullPath($env:NFSMW_PORT_WORK_ROOT)
} else {
    $defaultRoot
}

if (-not (Test-Path -LiteralPath $workRoot)) {
    Write-Host "No existe la carpeta temporal: $workRoot"
    exit 0
}

if ($WhatIf) {
    Remove-Item -LiteralPath $workRoot -Recurse -Force -WhatIf
} else {
    Remove-Item -LiteralPath $workRoot -Recurse -Force
    Write-Host "Eliminada la carpeta temporal: $workRoot"
}
