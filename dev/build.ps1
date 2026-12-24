# SPDX-License-Identifier: Apache-2.0
param([string]$OutputFile = "$PSScriptRoot\BrightWheel.exe")
$ErrorActionPreference = 'Stop'
$stage = Join-Path ([IO.Path]::GetTempPath()) ('bw-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    $lib = Join-Path $stage 'mag.a'
    $def = Join-Path $stage 'mag.def'
    @'
LIBRARY Magnification.dll
EXPORTS
MagInitialize
MagUninitialize
MagGetFullscreenColorEffect
MagSetFullscreenColorEffect
'@ | Set-Content -Encoding ascii -LiteralPath $def
    & dlltool -d $def -l $lib
    if ($LASTEXITCODE) {throw 'Failed to generate the import library'}
    & g++ -std=c++17 -Os -s -static -municode -mwindows -Wall -fno-exceptions -fno-rtti -flto -ffunction-sections -fdata-sections '-Wl,--gc-sections' "$PSScriptRoot\BrightWheel.cpp" -o $OutputFile $lib -ldxva2 -lgdi32 -lpowrprof -ladvapi32 -lshell32 -limm32
    if ($LASTEXITCODE) {throw 'Compilation failed'}
} finally {
    Remove-Item -LiteralPath $def,$lib -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $stage -ErrorAction SilentlyContinue
}
