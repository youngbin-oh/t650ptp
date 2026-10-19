param([string]$EwdkDrive='F:')
$ErrorActionPreference='Stop'
$t650Root=$PSScriptRoot
$t650Dist=Join-Path $t650Root 'dist'
$t650Build=Join-Path $t650Root 'driver\x64\Release\T650Ptp'
$t650Kit=Join-Path $EwdkDrive 'Program Files\Windows Kits\10\bin\10.0.26100.0'
New-Item -ItemType Directory -Path $t650Dist -Force | Out-Null
Copy-Item -LiteralPath "$t650Build\T650Ptp.dll","$t650Build\T650Ptp.inf" -Destination $t650Dist -Force
$t650Cert=Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert |
    Where-Object { $_.Subject -eq 'CN=T650PtpTest' -and $_.HasPrivateKey } |
    Sort-Object NotAfter -Descending | Select-Object -First 1
if (-not $t650Cert) { throw 'Existing T650PtpTest signing certificate not found' }
Export-Certificate -Cert $t650Cert -FilePath "$t650Dist\T650PtpTest.cer" -Force | Out-Null
& "$t650Kit\x64\signtool.exe" sign /fd sha256 /sha1 $t650Cert.Thumbprint "$t650Dist\T650Ptp.dll"
if ($LASTEXITCODE) { throw 'DLL signature failed' }
& "$t650Kit\x86\inf2cat.exe" "/driver:$t650Dist" /os:10_X64
if ($LASTEXITCODE) { throw 'Catalog generation failed' }
& "$t650Kit\x64\signtool.exe" sign /fd sha256 /sha1 $t650Cert.Thumbprint "$t650Dist\T650Ptp.cat"
if ($LASTEXITCODE) { throw 'Catalog signature failed' }
& "$t650Kit\x64\signtool.exe" verify /pa /v /c "$t650Dist\T650Ptp.cat" "$t650Dist\T650Ptp.dll"
if ($LASTEXITCODE) { throw 'Signed catalog does not verify the DLL' }
Get-FileHash "$t650Dist\T650Ptp.dll","$t650Dist\T650Ptp.inf","$t650Dist\T650Ptp.cat" |
    ConvertTo-Json | Set-Content -Encoding utf8 "$t650Dist\hashes.json"
