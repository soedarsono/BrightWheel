# SPDX-License-Identifier: Apache-2.0
# Run from PowerShell on Windows. Never call --test here. It writes to real hardware.
param([string]$Toolchain = 'stable-x86_64-pc-windows-gnu')
$ErrorActionPreference = 'Stop'

function Invoke-BrightWheelCargo {
    & cargo "+$Toolchain" @args
    if ($LASTEXITCODE) { throw "cargo $args failed with code $LASTEXITCODE" }
}

Push-Location "$PSScriptRoot/rust-mirror"
try {
    Invoke-BrightWheelCargo fmt --check
    Invoke-BrightWheelCargo clippy --locked --all-targets '--' -D warnings
    Invoke-BrightWheelCargo build --release --locked
    Invoke-BrightWheelCargo test --release --locked
    Invoke-BrightWheelCargo test --release --locked --features standard-color
} finally {
    Pop-Location
}

$binary = Join-Path ([IO.Path]::GetTempPath()) ("BrightWheel-{0}.exe" -f [guid]::NewGuid())
try {
    foreach ($standard in $false, $true) {
        & "$PSScriptRoot/build.ps1" -SingleCore -StandardColor:$standard -OutputFile $binary
        & "$PSScriptRoot/tests/run.ps1" -StandardColor:$standard
    }
} finally {
    Remove-Item -LiteralPath $binary -ErrorAction SilentlyContinue
}
