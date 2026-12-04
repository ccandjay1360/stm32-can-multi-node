param(
    [Parameter(Mandatory = $true)][string]$ProjectDir,
    [ValidateSet('Build', 'Rebuild', 'Open')][string]$Mode = 'Build',
    [string]$KeilExe = 'D:\Keil5MDK\UV4\UV4.exe'
)
$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path -LiteralPath $ProjectDir).Path
$config = Get-Content -Raw -LiteralPath (Join-Path $projectRoot 'project.json') | ConvertFrom-Json
if ($config.driver_mode -eq 'cubemx') {
    & python (Join-Path $projectRoot 'scripts\cubemx_sync.py') --project $projectRoot
    if ($LASTEXITCODE -ne 0) { throw 'CubeMX project sync failed; inspect .cubemx\last-sync-error.log' }
    $config = Get-Content -Raw -LiteralPath (Join-Path $projectRoot 'project.json') | ConvertFrom-Json
}
$projectFile = Join-Path $projectRoot ('MDK-ARM\' + $config.name + '.uvprojx')
if (-not (Test-Path -LiteralPath $KeilExe)) { throw "Keil not found: $KeilExe" }
if ($Mode -eq 'Open') {
    # This task deliberately opens the interactive IDE for the user.
    Start-Process -FilePath $KeilExe -ArgumentList ('"' + $projectFile + '"')
    exit 0
}
$buildDir = Join-Path $projectRoot 'build\Keil'
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
$log = Join-Path $buildDir 'build.log'
$flag = if ($Mode -eq 'Rebuild') { '-r' } else { '-b' }
$arguments = @($flag, ('"' + $projectFile + '"'), '-t', ('"' + $config.target + '"'), '-o', ('"' + $log + '"'), '-j0')
$process = Start-Process -FilePath $KeilExe -ArgumentList $arguments -WindowStyle Hidden -Wait -PassThru
if (Test-Path -LiteralPath $log) { Get-Content -LiteralPath $log }
# uVision exit code 1 is warnings, 2 or greater means errors/failure.
if ($process.ExitCode -ge 2 -or $process.ExitCode -lt 0) { throw "Keil failed: exit $($process.ExitCode); log: $log" }
Write-Host "Keil finished: exit $($process.ExitCode); log: $log"
