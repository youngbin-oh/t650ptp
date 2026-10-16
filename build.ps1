#requires -RunAsAdministrator
<#
.SYNOPSIS
  Build + test-sign the T650Ptp UMDF driver using the EWDK ISO.
.PARAMETER EwdkIso
  Path to the mounted/mountable EWDK ISO (default: tools\ewdk.iso).
.EXAMPLE
  .\build.ps1
#>
param(
    [string]$EwdkIso = "$PSScriptRoot\tools\ewdk.iso",
    [string]$Config = "Release"
)
$ErrorActionPreference = 'Stop'
$driver = "$PSScriptRoot\driver"
$dist   = "$PSScriptRoot\dist"

# --- locate / mount EWDK -------------------------------------------------
$ewdkDrive = $null
$img = Get-DiskImage -ImagePath $EwdkIso -ErrorAction SilentlyContinue
if (-not $img -or -not $img.Attached) {
    $img = Mount-DiskImage -ImagePath $EwdkIso -PassThru
}
$ewdkDrive = ($img | Get-Volume).DriveLetter + ':'
$launch = "$ewdkDrive\BuildEnv\SetupBuildEnv.cmd"
if (-not (Test-Path $launch)) { throw "EWDK SetupBuildEnv.cmd not found on $ewdkDrive" }
Write-Host "EWDK mounted at $ewdkDrive"

# --- build ---------------------------------------------------------------
$cmd = 'call "{0}" && cd /d "{1}" && msbuild T650Ptp.vcxproj /p:Configuration={2};Platform=x64 /m /v:m' -f $launch, $driver, $Config
cmd /c $cmd
if ($LASTEXITCODE) { throw "msbuild failed ($LASTEXITCODE)" }

New-Item -ItemType Directory -Force -Path $dist | Out-Null
$out = Join-Path $driver "x64\$Config\T650Ptp"
if (-not (Test-Path "$out\T650Ptp.dll")) {
    # VS layout may place binaries elsewhere; hunt
    $dll = Get-ChildItem $driver -Recurse -Filter T650Ptp.dll | Select-Object -First 1
    if ($dll) { $out = $dll.DirectoryName } else { throw "T650Ptp.dll not produced" }
}
Copy-Item "$out\T650Ptp.dll", "$out\T650Ptp.inf" -Destination $dist -Force

# --- catalog + test signature ---------------------------------------------
$toolsDir = Get-ChildItem "$ewdkDrive\Program Files\Windows Kits\10\bin" -Directory -Filter '10.0.*' |
            Sort-Object Name -Descending | Select-Object -First 1 -ExpandProperty FullName
$env:PATH = "$toolsDir\x64;$toolsDir\x86;$env:PATH"

Push-Location $dist
try {
    & inf2cat /driver:. /os:10_X64 /verbose
    if ($LASTEXITCODE) { throw "inf2cat failed" }

    $cert = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert |
            Where-Object Subject -eq 'CN=T650PtpTest' | Select-Object -First 1
    if (-not $cert) {
        $cert = New-SelfSignedCertificate -Type CodeSigningCert `
            -Subject 'CN=T650PtpTest' -CertStoreLocation Cert:\CurrentUser\My `
            -HashAlgorithm SHA256 -KeyUsage DigitalSignature -KeyLength 2048 `
            -NotAfter (Get-Date).AddYears(5)
    }
    Export-Certificate -Cert $cert -FilePath "$dist\T650PtpTest.cer" -Force | Out-Null

    & signtool sign /fd sha256 /td sha256 /tr http://timestamp.digicert.com `
        /sha1 $cert.Thumbprint T650Ptp.dll T650Ptp.cat
    if ($LASTEXITCODE) { Write-Warning "timestamping failed; signing without TSA"; `
        & signtool sign /fd sha256 /sha1 $cert.Thumbprint T650Ptp.dll T650Ptp.cat }
}
finally { Pop-Location }

# --- release zip: scripts at root + dist\ so install.cmd works on extract ---
$stage = "$PSScriptRoot\release-stage"
Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path "$stage\dist" | Out-Null
Copy-Item "$dist\*" "$stage\dist\" -Force -Exclude *.zip
Copy-Item "$PSScriptRoot\install.ps1", "$PSScriptRoot\uninstall.ps1", `
          "$PSScriptRoot\install.cmd", "$PSScriptRoot\uninstall.cmd" `
          -Destination $stage -Force
$zip = "$dist\T650Ptp.zip"
Remove-Item $zip -Force -ErrorAction SilentlyContinue
Compress-Archive -Path "$stage\*" -DestinationPath $zip -Force
Remove-Item $stage -Recurse -Force

Write-Host "Done -> $dist"
Get-ChildItem $dist | Format-Table Name, Length
