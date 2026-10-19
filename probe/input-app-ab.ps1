#requires -RunAsAdministrator
param([Parameter(Mandatory=$true)][string]$Prefix)
$ErrorActionPreference='Stop'
$t650Stopped=@()
$t650Events=@()
function Record-T650Event($Kind,$Data) {
    $script:t650Events += [pscustomobject]@{At=(Get-Date -Format o);Event=$Kind;Data=$Data}
    $script:t650Events | ConvertTo-Json -Depth 6 | Set-Content ($Prefix+'.apps.json') -Encoding utf8
}
try {
    $t650Deadline=(Get-Date).AddMinutes(10)
    while (-not (Test-Path -LiteralPath ($Prefix+'.pause-request'))) {
        if ((Get-Date) -gt $t650Deadline) {throw 'No user-start signal within 10 minutes'}
        Start-Sleep -Milliseconds 250
    }
    # Capture exact executable and arguments so the same applications can return.
    $t650Apps=@(Get-CimInstance Win32_Process | Where-Object Name -match '^(AutoHotkeyU64|GestureSign|Lingoes)\.exe$')
    foreach ($t650App in $t650Apps) {
        if (-not $t650App.ExecutablePath -or -not $t650App.CommandLine) {throw 'Cannot record restart command'}
        $t650Exe=$t650App.ExecutablePath
        if (-not (Test-Path -LiteralPath $t650Exe)) {throw "Restart executable unavailable: $t650Exe"}
        $t650Prefix='"'+$t650Exe+'"'
        if (-not $t650App.CommandLine.StartsWith($t650Prefix,[StringComparison]::OrdinalIgnoreCase)) {
            throw "Unexpected command format for $($t650App.Name)"
        }
        $t650Saved=[pscustomobject]@{Name=$t650App.Name;Id=$t650App.ProcessId;Exe=$t650Exe;Arguments=$t650App.CommandLine.Substring($t650Prefix.Length).Trim()}
        Stop-Process -Id $t650App.ProcessId -Force -ErrorAction Stop
        $t650Stopped += $t650Saved
        Record-T650Event 'stopped' $t650Saved
    }
    @{At=(Get-Date -Format o);Stopped=@($t650Stopped.Name)} | ConvertTo-Json |
        Set-Content ($Prefix+'.pause-ready') -Encoding utf8
    # Restore even if the test UI crashes or the user leaves the test.
    $t650Deadline=(Get-Date).AddMinutes(3)
    while (-not (Test-Path -LiteralPath ($Prefix+'.restore-request')) -and (Get-Date) -lt $t650Deadline) {
        Start-Sleep -Milliseconds 250
    }
} catch {
    Record-T650Event 'error' $_.Exception.Message
    $_.Exception.Message | Set-Content ($Prefix+'.pause-error') -Encoding utf8
} finally {
    foreach ($t650App in $t650Stopped) {
        try {
            $t650Existing=@(Get-Process -Name ([IO.Path]::GetFileNameWithoutExtension($t650App.Name)) -ErrorAction SilentlyContinue)
            if ($t650Existing.Count) {Record-T650Event 'already_running' $t650App.Name;continue}
            $t650Start=@{FilePath=$t650App.Exe;WorkingDirectory=(Split-Path $t650App.Exe);WindowStyle='Hidden';PassThru=$true}
            if ($t650App.Arguments) {$t650Start.ArgumentList=$t650App.Arguments}
            $t650New=Start-Process @t650Start
            Record-T650Event 'restart_started' @{Name=$t650App.Name;Id=$t650New.Id}
        } catch {Record-T650Event 'restart_error' @{Name=$t650App.Name;Message=$_.Exception.Message}}
    }
    if ($t650Stopped.Count) {
        Start-Sleep -Seconds 3
        $t650Restored=@(Get-CimInstance Win32_Process | Where-Object Name -match '^(AutoHotkeyU64|GestureSign|Lingoes)\.exe$' |
            Select-Object ProcessId,Name,ExecutablePath,CommandLine)
        Record-T650Event 'restore_verification' $t650Restored
    }
    Record-T650Event 'finished' @{}
}
