[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',
    [switch]$RunSmokeTest,
    [string[]]$ParityCartridge = @()
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$buildDirectory = Join-Path $root 'build-tx816'
$cmake = (Get-Command cmake -ErrorAction Stop).Source

& $cmake -S $root -B $buildDirectory '-DJUCE_COPY_PLUGIN_AFTER_BUILD=FALSE'
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }

if ($RunSmokeTest) {
    & $cmake --build $buildDirectory --config Debug --target TX816SmokeTest
    if ($LASTEXITCODE -ne 0) { throw 'TX816SmokeTest build failed.' }

    & (Join-Path $buildDirectory 'Source\TX816SmokeTest_artefacts\Debug\TX816SmokeTest.exe')
    if ($LASTEXITCODE -ne 0) { throw 'TX816 smoke test failed.' }

    if ($ParityCartridge.Count -gt 0) {
        & $cmake --build $buildDirectory --config Release --target TX816ParityRender
        if ($LASTEXITCODE -ne 0) { throw 'TX816ParityRender build failed.' }

        & (Join-Path $buildDirectory 'Source\TX816ParityRender_artefacts\Release\TX816ParityRender.exe') @ParityCartridge
        if ($LASTEXITCODE -ne 0) { throw 'TX816 cartridge parity failed.' }
    }
}

& $cmake --build $buildDirectory --config $Configuration --target TX816_VST3
if ($LASTEXITCODE -ne 0) { throw 'TX816 VST3 build failed.' }

$plugin = Join-Path $buildDirectory "Source\TX816_artefacts\$Configuration\VST3\Dexed-TX816.vst3"
if (-not (Test-Path -LiteralPath $plugin)) { throw "Expected VST3 package was not produced: $plugin" }

Write-Host "TX816 VST3 ready: $plugin"
