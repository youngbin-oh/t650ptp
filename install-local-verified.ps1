#requires -RunAsAdministrator
$ErrorActionPreference='Stop'
$t650Root=$PSScriptRoot
$t650Evidence='C:\Users\young\Documents\Codex\2026-10-19\t650-fix'
Start-Transcript -Path "$t650Evidence\install-1.0.0.30.log" -Force
try {
    Get-CimInstance Win32_Process | Where-Object Name -match '^(AutoHotkey.*|GestureSign|Lingoes)\.exe$' |
        Select-Object ProcessId,ParentProcessId,Name,ExecutablePath,CommandLine |
        ConvertTo-Json -Depth 3 | Set-Content "$t650Evidence\input-apps-before-30.json" -Encoding utf8
    Get-Process WUDFHost -ErrorAction SilentlyContinue | Where-Object {
        $_.Modules | Where-Object ModuleName -ieq 'T650Ptp.dll'
    } | ForEach-Object {
        [pscustomobject]@{Id=$_.Id;PriorityClass=[string]$_.PriorityClass;BasePriority=$_.BasePriority;
            Threads=@($_.Threads | Select-Object Id,BasePriority,CurrentPriority)}
    } | ConvertTo-Json -Depth 5 | Set-Content "$t650Evidence\host-before-30.json" -Encoding utf8
    & "$t650Root\install.ps1" -KeepCooked
    Start-Sleep -Seconds 3
    $t650Expected=(Get-FileHash "$t650Root\dist\T650Ptp.dll").Hash
    $t650Modules=@(Get-Process WUDFHost -ErrorAction SilentlyContinue | ForEach-Object {
        $t650Pid=$_.Id
        $t650HostPriority=[string]$_.PriorityClass
        $t650BasePriority=$_.BasePriority
        $t650Threads=@($_.Threads | Select-Object Id,BasePriority,CurrentPriority)
        $_.Modules | Where-Object ModuleName -ieq 'T650Ptp.dll' | ForEach-Object {
            [pscustomobject]@{Pid=$t650Pid;Path=$_.FileName;Hash=(Get-FileHash $_.FileName).Hash;
                PriorityClass=$t650HostPriority;BasePriority=$t650BasePriority;Threads=$t650Threads}
        }
    })
    $t650Pnp=@(Get-CimInstance Win32_PnPSignedDriver | Where-Object DeviceName -eq 'T650 Precision Touchpad' |
        Select-Object DeviceName,DeviceID,DriverVersion,InfName)
    $t650Cooked=@(Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'USB\VID_046D&PID_C52B&MI_01\*' |
        Select-Object InstanceId,Status,Problem)
    $t650Result=[ordered]@{At=(Get-Date -Format o);ExpectedHash=$t650Expected;Modules=$t650Modules;Drivers=$t650Pnp;Cooked=$t650Cooked}
    $t650Result | ConvertTo-Json -Depth 5 | Set-Content "$t650Evidence\install-1.0.0.30-result.json" -Encoding utf8
    if (-not ($t650Modules | Where-Object Hash -eq $t650Expected)) {throw 'New DLL mapping not verified'}
    if (-not ($t650Pnp | Where-Object DriverVersion -eq '1.0.0.30')) {throw 'Selected driver version differs'}
    Write-Host 'VERIFIED: selected package 1.0.0.30 and loaded DLL hash match.'
} catch {
    $_ | Out-String | Set-Content "$t650Evidence\install-1.0.0.30-error.txt"
    throw
} finally { Stop-Transcript }
