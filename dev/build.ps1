# SPDX-License-Identifier: Apache-2.0
param([string]$OutputFile = "$PSScriptRoot\BrightWheel.exe")
$ErrorActionPreference = 'Stop'
$stage = Join-Path ([IO.Path]::GetTempPath()) ('bw-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    $resource = Join-Path $stage 'app-resources.o'
    & windres --include-dir $PSScriptRoot --input "$PSScriptRoot\BrightWheel.rc" --output $resource
    if ($LASTEXITCODE) {throw 'Failed to embed the Windows application manifest'}
    & g++ -std=c++17 -Os -s -static -municode -mwindows -Wall -fno-exceptions -fno-rtti -flto -ffunction-sections -fdata-sections '-Wl,--gc-sections' "$PSScriptRoot\BrightWheel.cpp" -o $OutputFile $resource -lgdi32 -lpowrprof -ladvapi32 -lshell32 -limm32
    if ($LASTEXITCODE) {throw 'Compilation failed'}
} finally {
    Remove-Item -LiteralPath $resource -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $stage -ErrorAction SilentlyContinue
}
