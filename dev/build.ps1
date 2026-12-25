# SPDX-License-Identifier: Apache-2.0
param(
    [string]$OutputFile = "$PSScriptRoot\BrightWheel.exe",
    [switch]$SegmentHeap,
    [switch]$SingleCore,
    [switch]$LocalColor, # Retained for existing build commands.
    [switch]$StandardColor
)
$ErrorActionPreference = 'Stop'
if ($LocalColor -and $StandardColor) { throw 'Choose only one color mode.' }
$resource = Join-Path ([IO.Path]::GetTempPath()) ("BrightWheel-{0}.o" -f [guid]::NewGuid())
try {
    $resources = @()
    if (!$SegmentHeap) { $resources += '-DBW_CLASSIC_HEAP' }
    & windres @resources --include-dir $PSScriptRoot --input "$PSScriptRoot\BrightWheel.rc" --output $resource
    if ($LASTEXITCODE) { throw 'Could not compile the tray icons and manifest.' }

    $flags = @('-std=c++17', '-Oz', '-flto', '-s', '-nostdlib', '-municode', '-mwindows',
        '-fno-exceptions', '-fno-rtti', '-Wall', '-Wextra',
        '-Wl,--entry,entry,--no-insert-timestamp,--gc-sections,--dynamicbase,--nxcompat,--high-entropy-va')
    if ($StandardColor) { $flags += '-DBW_STANDARD_COLOR' }
    & g++ @flags "$PSScriptRoot\BrightWheel.cpp" $resource -lkernel32 -luser32 -lgdi32 -o $OutputFile
    if ($LASTEXITCODE) { throw 'Could not build BrightWheel.' }

    # Optional experiment, applied only to this freshly linked unsigned binary.
    # IMAGE_FILE_UP_SYSTEM_ONLY restricts the entire process to one logical CPU.
    if ($SingleCore) {
        $path = (Resolve-Path -LiteralPath $OutputFile).ProviderPath
        $image = [IO.File]::ReadAllBytes($path)
        $pe = [BitConverter]::ToInt32($image,60)
        if ([BitConverter]::ToUInt32($image,$pe) -ne 0x4550 -or
            [BitConverter]::ToUInt16($image,$pe+4) -ne 0x8664 -or
            [BitConverter]::ToUInt16($image,$pe+24) -ne 0x20b) { throw 'Expected x64 PE32+' }
        $image[$pe+23] = $image[$pe+23] -bor 0x40
        # Clear the obsolete optional checksum on this user-mode EXE.
        [Array]::Clear($image,$pe+24+64,4)
        [IO.File]::WriteAllBytes($path,$image)
    }
    $headers = & objdump -p $OutputFile
    if ($LASTEXITCODE) { throw 'Could not inspect the executable.' }
    $imports = @($headers | ForEach-Object { if ($_ -match 'DLL Name:\s*(\S+)') { $matches[1].ToLowerInvariant() } })
    $expected = @('kernel32.dll', 'user32.dll', 'gdi32.dll')
    if (Compare-Object $expected $imports) { throw "Unexpected DLL imports: $imports" }
    Write-Output "Verified PE imports: $($imports -join ', ')"
} finally {
    if (Test-Path -LiteralPath $resource) { Remove-Item -LiteralPath $resource }
}
