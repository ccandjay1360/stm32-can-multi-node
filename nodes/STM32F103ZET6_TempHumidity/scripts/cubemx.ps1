param(
    [Parameter(Mandatory = $true)][string]$ProjectDir,
    [ValidateSet('Open', 'Generate')][string]$Mode = 'Open',
    [string]$CubeMXExe = 'D:\STM32CubeMX\STM32CubeMX.exe'
)
$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path -LiteralPath $ProjectDir).Path
$config = Get-Content -Raw -LiteralPath (Join-Path $projectRoot 'project.json') | ConvertFrom-Json
if ($config.driver_mode -ne 'cubemx') { throw 'Only the migrated HAL projects have .ioc configuration.' }
if (-not (Test-Path -LiteralPath $CubeMXExe)) { throw "CubeMX not found: $CubeMXExe" }
if ($Mode -eq 'Open') {
    # User invokes this mode to open the interactive CubeMX editor.
    $iocPath = Join-Path $projectRoot ($config.name + '.ioc')
    Start-Process -FilePath $CubeMXExe -ArgumentList ('"' + $iocPath + '"')
    exit 0
}
& python (Join-Path $projectRoot 'scripts\cubemx_generate.py') --project $projectRoot --cubemx $CubeMXExe
if ($LASTEXITCODE -ne 0) { throw 'CubeMX generation/sync failed; inspect .cubemx\generate.log' }
