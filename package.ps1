# SPDX-License-Identifier: Apache-2.0
param([string]$MakeNSIS='makensis.exe')
$ErrorActionPreference='Stop'
$compiler=(Get-Command $MakeNSIS -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
$stage=Join-Path ([IO.Path]::GetTempPath()) ('bw-setup-'+[guid]::NewGuid())
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    foreach($file in 'setup.nsi','LICENSE'){ Copy-Item -LiteralPath "$PSScriptRoot\$file" -Destination $stage }
    & "$PSScriptRoot\build.ps1" -OutputFile "$stage\BrightWheel.exe"
    & $compiler /V2 "$stage\setup.nsi"
    if($LASTEXITCODE){throw 'Could not compile installer'}
    & $compiler /V2 /DMAKE_REMOVER "$stage\setup.nsi"
    if($LASTEXITCODE){throw 'Could not compile uninstaller generator'}
    $process=Start-Process -FilePath "$stage\MakeRemover.exe" -WindowStyle Hidden -Wait -PassThru
    if($process.ExitCode -or !(Test-Path -LiteralPath "$stage\Uninstall BrightWheel.exe")){throw 'Missing uninstaller'}
    $release='Install BrightWheel.exe','Uninstall BrightWheel.exe','LICENSE'
    $archive=Join-Path $PSScriptRoot 'BrightWheel-Windows-x64.zip'
    Compress-Archive -LiteralPath ($release | ForEach-Object {Join-Path $stage $_}) -DestinationPath $archive -Force
    Get-Item -LiteralPath $archive
} finally {
    foreach($file in 'setup.nsi','LICENSE','BrightWheel.exe','MakeRemover.exe','Install BrightWheel.exe','Uninstall BrightWheel.exe'){
        Remove-Item -LiteralPath (Join-Path $stage $file) -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $stage -ErrorAction SilentlyContinue
}
