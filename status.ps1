$os = (Get-CimInstance Win32_OperatingSystem)
Write-Output ("OS build: " + $os.BuildNumber)
$bv = Get-BitLockerVolume C:
Write-Output ("BitLocker: " + $bv.ProtectionStatus + " enc=" + $bv.EncryptionPercentage + "%")
try {
    $sb = Confirm-SecureBootUEFI
    Write-Output ("SecureBoot: " + $sb)
} catch { Write-Output "SecureBoot: (cannot query)" }
$ts = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control' -Name SystemStartOptions -ErrorAction SilentlyContinue).SystemStartOptions
Write-Output ("StartOptions: " + $ts)
