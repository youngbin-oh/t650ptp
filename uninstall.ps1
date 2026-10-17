#requires -RunAsAdministrator
<#
.SYNOPSIS
  Remove the T650Ptp virtual device and its driver package.
#>
$ErrorActionPreference = 'Continue'

# remove all matching device nodes
Get-PnpDevice | Where-Object {
    $_.InstanceId -like 'ROOT\T650PTP*' -or $_.FriendlyName -eq 'T650 Precision Touchpad'
} | ForEach-Object {
    Write-Host "removing $($_.InstanceId)"
    pnputil /remove-device $_.InstanceId
}

# remove driver package from the store
foreach ($oem in (pnputil /enum-drivers |
    Select-String -Pattern 'oem\d+\.inf' -AllMatches |
    ForEach-Object { $_.Matches.Value } | Select-Object -Unique)) {
    $info = pnputil /enum-drivers /driver $oem 2>$null | Out-String
    if ($info -match 'T650Ptp|T650 Precision') {
        pnputil /delete-driver $oem /uninstall /force
    }
}
# restore cooked-input interfaces we disabled at install time.
# Prefer the recorded set; fall back to every disabled C52B MI_01 so
# nothing is left dead even if the state file was lost.
$stateFile = 'C:\ProgramData\T650Ptp\cooked-disabled.txt'
$recorded = @()
if (Test-Path $stateFile) {
    $recorded = @(Get-Content $stateFile | Where-Object { $_ -match 'MI_01' })
}
$toRestore = Get-PnpDevice | Where-Object {
    $_.InstanceId -like 'USB\VID_046D&PID_C52B&MI_01*' -and $_.Status -eq 'Error'
}
foreach ($d in $toRestore) {
    Write-Host "re-enabling $($d.InstanceId)"
    Enable-PnpDevice -InstanceId $d.InstanceId -Confirm:$false -ErrorAction SilentlyContinue
}
foreach ($id in $recorded) {
    $dev = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue
    if ($dev -and $dev.Status -ne 'OK') {
        Write-Host "re-enabling recorded $id"
        Enable-PnpDevice -InstanceId $id -Confirm:$false -ErrorAction SilentlyContinue
    }
}
Remove-Item $stateFile -Force -ErrorAction SilentlyContinue

Write-Host "done"
