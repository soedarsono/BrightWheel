# SPDX-License-Identifier: Apache-2.0
param([switch]$LocalColor)
$options = @()
if ($LocalColor) { $options += '-DBW_LOCAL_COLOR' }
$ErrorActionPreference='Stop'
foreach($test in 'shell-test','arena-test','monitor-worker','tray-state','popup','power-menu'){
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
