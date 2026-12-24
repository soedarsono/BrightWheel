# SPDX-License-Identifier: Apache-2.0
param([string]$OutputFile = "$PSScriptRoot\BrightWheel.exe")
$ErrorActionPreference = 'Stop'
$resource = Join-Path ([IO.Path]::GetTempPath()) ("BrightWheel-{0}.o" -f [guid]::NewGuid())
try {
    & windres --include-dir $PSScriptRoot --input "$PSScriptRoot\BrightWheel.rc" --output $resource
    if ($LASTEXITCODE) { throw 'Could not compile the tray icons and manifest.' }

    $flags = @('-std=c++17', '-Os', '-s', '-nostdlib', '-municode', '-mwindows',
        '-fno-exceptions', '-fno-rtti', '-Wall', '-Wextra',
        '-Wl,--entry,entry,--gc-sections,--dynamicbase,--nxcompat,--high-entropy-va')
    & g++ @flags "$PSScriptRoot\BrightWheel.cpp" $resource -lkernel32 -luser32 -lgdi32 -lshell32 -o $OutputFile
    if ($LASTEXITCODE) { throw 'Could not build BrightWheel.' }

    $headers = & objdump -p $OutputFile
    if ($LASTEXITCODE) { throw 'Could not inspect the executable.' }
    $imports = @($headers | ForEach-Object { if ($_ -match 'DLL Name:\s*(\S+)') { $matches[1].ToLowerInvariant() } })
    $expected = @('kernel32.dll', 'user32.dll', 'shell32.dll', 'gdi32.dll')
    if (Compare-Object $expected $imports) { throw "Unexpected DLL imports: $imports" }
    Write-Output "Verified PE imports: $($imports -join ', ')"
} finally {
    if (Test-Path -LiteralPath $resource) { Remove-Item -LiteralPath $resource }
}
