# SPDX-License-Identifier: Apache-2.0
param([string]$MakeNSIS='makensis.exe')
$ErrorActionPreference='Stop'
$compiler=(Get-Command $MakeNSIS -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
$stage=Join-Path ([IO.Path]::GetTempPath()) ('bw-setup-'+[guid]::NewGuid())
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    Copy-Item -LiteralPath "$PSScriptRoot\setup.nsi" -Destination $stage
    Copy-Item -LiteralPath "$PSScriptRoot\..\LICENSE.txt" -Destination "$stage\LICENSE"
    & "$PSScriptRoot\build.ps1" -OutputFile "$stage\BrightWheel.exe"
    & $compiler /V2 "$stage\setup.nsi"
    if($LASTEXITCODE){throw 'Could not compile installer'}
    & $compiler /V2 /DMAKE_REMOVER "$stage\setup.nsi"
    if($LASTEXITCODE){throw 'Could not compile uninstaller generator'}
    $process=Start-Process -FilePath "$stage\MakeRemover.exe" -WindowStyle Hidden -Wait -PassThru
    if($process.ExitCode -or !(Test-Path -LiteralPath "$stage\Uninstall.exe")){throw 'Missing uninstaller'}
    $release='Install.exe','Uninstall.exe','LICENSE'
    $archive=Join-Path $PSScriptRoot 'BrightWheel.zip'
    Compress-Archive -LiteralPath ($release | ForEach-Object {Join-Path $stage $_}) -DestinationPath $archive -Force
    Get-Item -LiteralPath $archive
} finally {
    foreach($file in 'setup.nsi','LICENSE','BrightWheel.exe','MakeRemover.exe','Install.exe','Uninstall.exe'){
        Remove-Item -LiteralPath (Join-Path $stage $file) -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $stage -ErrorAction SilentlyContinue
}
