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
# restore cooked-input interfaces we disabled at install time
Get-PnpDevice | Where-Object {
    $_.InstanceId -like 'USB\VID_046D&PID_C52B&MI_01*' -and $_.Status -eq 'Error'
} | ForEach-Object {
    Write-Host "re-enabling $($_.InstanceId)"
    Enable-PnpDevice -InstanceId $_.InstanceId -Confirm:$false
}

Write-Host "done"
