$c = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert |
     Where-Object Subject -eq 'CN=T650PtpTest' | Select-Object -First 1
if (-not $c) {
    $c = New-SelfSignedCertificate -Type CodeSigningCert `
        -Subject 'CN=T650PtpTest' -CertStoreLocation Cert:\CurrentUser\My `
        -HashAlgorithm SHA256 -KeyUsage DigitalSignature -KeyLength 2048 `
        -NotAfter (Get-Date).AddYears(5)
}
Write-Output ("thumbprint: " + $c.Thumbprint)
New-Item -ItemType Directory -Force -Path "$PSScriptRoot\dist" | Out-Null
Export-Certificate -Cert $c -FilePath "$PSScriptRoot\dist\T650PtpTest.cer" -Force | Out-Null
Write-Output "cert exported to dist\T650PtpTest.cer"
