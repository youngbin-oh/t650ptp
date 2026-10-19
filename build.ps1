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
    [ValidateSet('Release', 'Debug')]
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
$cmd = 'call "{0}" amd64 && cd /d "{1}" && msbuild T650Ptp.vcxproj /p:Configuration={2};Platform=x64 /m /v:m' -f $launch, $driver, $Config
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
    $cert = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert |
            Where-Object { $_.Subject -eq 'CN=T650PtpTest' -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date) } |
            Sort-Object NotAfter -Descending | Select-Object -First 1
    if (-not $cert) {
        $cert = New-SelfSignedCertificate -Type CodeSigningCert `
            -Subject 'CN=T650PtpTest' -CertStoreLocation Cert:\CurrentUser\My `
            -HashAlgorithm SHA256 -KeyUsage DigitalSignature -KeyLength 2048 `
            -NotAfter (Get-Date).AddYears(5)
    }
    Export-Certificate -Cert $cert -FilePath "$dist\T650PtpTest.cer" -Force | Out-Null

    function Sign-T650File([string]$Path) {
        & signtool sign /fd sha256 /td sha256 /tr http://timestamp.digicert.com `
            /sha1 $cert.Thumbprint $Path
        if ($LASTEXITCODE) {
            Write-Warning "Timestamped signing failed for $Path; retrying without TSA"
            & signtool sign /fd sha256 /sha1 $cert.Thumbprint $Path
        }
        if ($LASTEXITCODE) { throw "Signing failed for $Path" }
    }

    # The catalog must hash the FINAL signed DLL. Signing the DLL after
    # inf2cat invalidates the catalog's file hash.
    Sign-T650File 'T650Ptp.dll'
    & inf2cat /driver:. /os:10_X64 /verbose
    if ($LASTEXITCODE) { throw "inf2cat failed" }
    Sign-T650File 'T650Ptp.cat'
}
finally { Pop-Location }

# --- release zip: scripts at root + dist\ so install.cmd works on extract ---
$stageParent = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot 'test-output'))
$stage = Join-Path $stageParent ('release-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path "$stage\dist" -Force | Out-Null
try {
    foreach ($name in 'T650Ptp.dll', 'T650Ptp.inf', 'T650Ptp.cat', 'T650PtpTest.cer') {
        Copy-Item -LiteralPath (Join-Path $dist $name) -Destination "$stage\dist\"
    }
    foreach ($name in 'install.ps1', 'uninstall.ps1', 'install.cmd', 'uninstall.cmd', 'README.md') {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $stage
    }
    New-Item -ItemType Directory -Path "$stage\docs" | Out-Null
    foreach ($name in 'local-1.0.0.30.md', 'code-scope-1.0.0.30.md', 'cleanup-1.0.0.31.md') {
        Copy-Item -LiteralPath (Join-Path "$PSScriptRoot\docs" $name) -Destination "$stage\docs\"
    }
    Compress-Archive -Path "$stage\*" -DestinationPath "$dist\T650Ptp.zip" -Force
}
finally {
    $resolvedStage = (Resolve-Path -LiteralPath $stage).Path
    if ([IO.Path]::GetDirectoryName($resolvedStage) -ne $stageParent) {
        throw "Refusing to remove a staging directory outside $stageParent"
    }
    Remove-Item -LiteralPath $resolvedStage -Recurse -Force
}

Write-Host "Done -> $dist"
Get-ChildItem $dist | Format-Table Name, Length
