# SPDX-License-Identifier: Apache-2.0
param(
    [switch]$LocalColor, # Retained for existing build commands.
    [switch]$StandardColor
)
$options = @()
if ($StandardColor) { $options += '-DBW_STANDARD_COLOR' }
$ErrorActionPreference='Stop'
if ($LocalColor -and $StandardColor) { throw 'Choose only one color mode.' }
foreach($test in 'shell-test','launch-test','arena-test','monitor-worker','tray-state','pending-test','startup-key','startup-cleanup','flux-test','hover-reuse','popup','power-menu'){
    if ($StandardColor -and $test -eq 'flux-test') { continue } # Adaptive handoff only.
    $destination=Join-Path ([IO.Path]::GetTempPath()) ("BrightWheel-{0}.exe" -f [guid]::NewGuid())
    try{
        & g++ @options -std=c++17 -DUNICODE -static -O2 "$PSScriptRoot/$test.cpp" -o $destination -lgdi32 -luser32 -lshell32
        if ($LASTEXITCODE) {throw "Compilation failed for $test"}
        & $destination
        if ($LASTEXITCODE) {throw "$test exited with code $LASTEXITCODE"}
    }finally{
        if (Test-Path -LiteralPath $destination) {Remove-Item -LiteralPath $destination}
    }
}
