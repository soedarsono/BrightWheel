# SPDX-License-Identifier: Apache-2.0
param(
    [string]$MakeNSIS='makensis.exe',
    [ValidatePattern('^[0-9a-fA-F]{40}$')][string]$CertificateThumbprint,
    [uri]$TimestampUrl
)
$ErrorActionPreference='Stop'
$compiler=(Get-Command $MakeNSIS -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
if ($CertificateThumbprint) {
    if (!$TimestampUrl -or $TimestampUrl.Scheme -notin 'http','https') {throw 'Supply an RFC 3161 timestamp URL from your certificate provider'}
    $signTool=(Get-Command signtool.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
} elseif ($TimestampUrl) {throw 'Supply a signing certificate thumbprint'}
function Protect-BrightWheelReleaseFile([string]$File) {
    if (!$CertificateThumbprint) {return}
    & $signTool sign /sha1 $CertificateThumbprint /fd SHA256 /tr $TimestampUrl.AbsoluteUri /td SHA256 $File
    if ($LASTEXITCODE) {throw "Signing failed for $File"}
    & $signTool verify /pa /all /tw $File
    if ($LASTEXITCODE) {throw "Signature verification failed for $File"}
}
$stage=Join-Path ([IO.Path]::GetTempPath()) ('bw-setup-'+[guid]::NewGuid())
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    Copy-Item -LiteralPath "$PSScriptRoot\setup.nsi" -Destination $stage
    Copy-Item -LiteralPath "$PSScriptRoot\..\LICENSE.txt" -Destination "$stage\LICENSE"
    & "$PSScriptRoot\build.ps1" -SingleCore -OutputFile "$stage\BrightWheel.exe"
    Protect-BrightWheelReleaseFile "$stage\BrightWheel.exe"
    & $compiler /V2 /DMAKE_REMOVER "$stage\setup.nsi"
    if($LASTEXITCODE){throw 'Could not compile uninstaller generator'}
    $process=Start-Process -FilePath "$stage\MakeRemover.exe" -WindowStyle Hidden -Wait -PassThru
    if($process.ExitCode -or !(Test-Path -LiteralPath "$stage\Uninstall.exe")){throw 'Missing uninstaller'}
    Protect-BrightWheelReleaseFile "$stage\Uninstall.exe"
    & $compiler /V2 /DPACKAGED_UNINSTALLER "$stage\setup.nsi"
    if($LASTEXITCODE){throw 'Could not compile installer'}
    Protect-BrightWheelReleaseFile "$stage\Install.exe"
    $release='BrightWheel.exe','Install.exe','Uninstall.exe','LICENSE'
    $archive=Join-Path $PSScriptRoot 'BrightWheel.zip'
    Compress-Archive -LiteralPath ($release | ForEach-Object {Join-Path $stage $_}) -DestinationPath $archive -Force
    Get-Item -LiteralPath $archive
} finally {
    foreach($file in 'setup.nsi','LICENSE','BrightWheel.exe','MakeRemover.exe','Install.exe','Uninstall.exe'){
        Remove-Item -LiteralPath (Join-Path $stage $file) -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $stage -ErrorAction SilentlyContinue
}
