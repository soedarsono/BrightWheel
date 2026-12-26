# SPDX-License-Identifier: Apache-2.0
# Run from PowerShell on Windows. Never call --test here. It writes to real hardware.
$ErrorActionPreference = 'Stop'

$binary = Join-Path ([IO.Path]::GetTempPath()) ("BrightWheel-{0}.exe" -f [guid]::NewGuid())
try {
    foreach ($standard in $false, $true) {
        & "$PSScriptRoot/build.ps1" -SingleCore -StandardColor:$standard -OutputFile $binary
        & "$PSScriptRoot/tests/run.ps1" -StandardColor:$standard
    }
} finally {
    Remove-Item -LiteralPath $binary -ErrorAction SilentlyContinue
}
