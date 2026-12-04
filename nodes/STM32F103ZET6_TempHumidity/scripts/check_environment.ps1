param([string]$KeilRoot = 'D:\Keil5MDK')
$ErrorActionPreference = 'Stop'
$files = [ordered]@{
    'Keil uVision' = 'UV4\UV4.exe'
    'ARM Compiler 5' = 'ARM\ARMCC\bin\armcc.exe'
    'ARM assembler' = 'ARM\ARMCC\bin\armasm.exe'
    'ARM linker' = 'ARM\ARMCC\bin\armlink.exe'
    'ST-Link driver' = 'ARM\STLink\ST-LINKIII-KEIL_SWO.dll'
    'F1 device pack' = 'ARM\PACK\Keil\STM32F1xx_DFP\2.2.0\Keil.STM32F1xx_DFP.pdsc'
    'F4 device pack' = 'ARM\PACK\Keil\STM32F4xx_DFP\2.17.1\Keil.STM32F4xx_DFP.pdsc'
}
$missing = 0
foreach ($item in $files.GetEnumerator()) {
    $file = Join-Path $KeilRoot $item.Value
    if (Test-Path -LiteralPath $file) { Write-Host ('[OK] ' + $item.Key + ': ' + $file) }
    else { Write-Host ('[MISSING] ' + $item.Key + ': ' + $file); $missing++ }
}
foreach ($tool in @('code', 'python')) {
    $command = Get-Command $tool -ErrorAction SilentlyContinue
    if ($command) { Write-Host ('[OK] ' + $tool + ': ' + $command.Source) }
    else { Write-Host ('[MISSING] ' + $tool); $missing++ }
}
$extensionRoot = Join-Path $env:USERPROFILE '.vscode\extensions'
$eide = @(Get-ChildItem -LiteralPath $extensionRoot -Directory -Filter 'cl.eide-*' -ErrorAction SilentlyContinue)
if ($eide.Count) { Write-Host ('[OK] EIDE: ' + ($eide.Name -join ', ')) }
else { Write-Host '[MISSING] EIDE extension'; $missing++ }
Write-Host 'This checks installed files only. It does not verify licensing, USB wiring, or a connected target.'
if ($missing) { exit 1 }
