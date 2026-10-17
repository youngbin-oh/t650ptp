#requires -RunAsAdministrator
<#
.SYNOPSIS
  Install the T650Ptp driver package and create the virtual touchpad device.

  Strategy: our driver is UMDF (user-mode), so the catalog signature only
  needs a Trusted Publisher cert - Secure Boot can usually stay ON.
  If binding fails with a signature error, rerun with -TestSigning after
  disabling Secure Boot.
.PARAMETER TestSigning
  Enable testsigning (needs Secure Boot OFF + reboot).
#>
param(
    [string]$Dist = "$PSScriptRoot\dist",
    [switch]$TestSigning,
    [switch]$KeepCooked   # do not disable the receiver's cooked input interface
)
$ErrorActionPreference = 'Stop'
$cer = "$Dist\T650PtpTest.cer"
$inf = "$Dist\t650ptp.inf"
if (-not (Test-Path $inf)) { $inf = "$Dist\T650Ptp.inf" }
$hwid = 'root\T650Ptp'

if (-not (Test-Path $inf)) { throw "Run build.cmd + package.cmd first (missing $inf)" }

# trust the test certificate (silent; needed for UMDF package signature)
if (Test-Path $cer) {
    Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
    Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null
    Write-Host "test cert trusted (Root + TrustedPublisher)"
}

$secboot = $false
try { $secboot = Confirm-SecureBootUEFI } catch {}
Write-Host "SecureBoot: $secboot"

if ($TestSigning) {
    if ($secboot) {
        throw "Secure Boot is ON - disable it in UEFI first, then rerun."
    }
    bcdedit /set testsigning on | Out-Null
    Write-Host "testsigning on"
}

Write-Host "adding driver package..."
pnputil /add-driver $inf /install
# pnputil exits non-zero on informational outcomes too (already-present,
# reboot-required=3010). Verify the result instead of trusting $LASTEXITCODE:
# the package must be in the driver store after this call.
$installed = pnputil /enum-drivers | Out-String
if ($installed -notmatch '(?i)t650ptp\.inf') {
    throw "pnputil /add-driver failed (signature? rerun with -TestSigning after SB off)"
}

# --- create the devnode ---------------------------------------------------
$src = @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;

public static class RootEnum
{
    [StructLayout(LayoutKind.Sequential)]
    struct SP_DEVINFO_DATA {
        public uint cbSize; public Guid ClassGuid;
        public uint DevInst; public IntPtr Reserved;
    }
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid ClassGuid, IntPtr hwndParent);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiCreateDeviceInfo(IntPtr DeviceInfoSet,
        string DeviceName, ref Guid ClassGuid, string DeviceDescription,
        IntPtr hwndParent, uint CreationFlags, ref SP_DEVINFO_DATA DeviceInfoData);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiSetDeviceRegistryProperty(IntPtr DeviceInfoSet,
        ref SP_DEVINFO_DATA DeviceInfoData, uint Property, byte[] PropertyBuffer,
        uint PropertyBufferSize);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiCallClassInstaller(uint InstallFunction,
        IntPtr DeviceInfoSet, ref SP_DEVINFO_DATA DeviceInfoData);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiSetSelectedDevice(IntPtr DeviceInfoSet,
        ref SP_DEVINFO_DATA DeviceInfoData);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiDestroyDeviceInfoList(IntPtr DeviceInfoSet);
    [DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool UpdateDriverForPlugAndPlayDevices(IntPtr hwndParent,
        string HardwareId, string FullInfPath, uint InstallFlags, out bool bRebootRequired);

    const uint DIF_REGISTERDEVICE = 0x00000019;
    const uint SPDRP_HARDWAREID   = 0x00000001;
    const uint DICD_GENERATE_ID   = 0x00000001;
    const uint INSTALLFLAG_FORCE  = 0x00000001;

    public static void Create(string hwid, string infPath)
    {
        Guid hidGuid = new Guid("745a17a0-74d3-11d0-b6fe-00a0c90f57da"); // HIDClass
        IntPtr set = SetupDiCreateDeviceInfoList(ref hidGuid, IntPtr.Zero);
        if (set == new IntPtr(-1)) throw new Win32Exception();
        try {
            var di = new SP_DEVINFO_DATA { cbSize = (uint)Marshal.SizeOf<SP_DEVINFO_DATA>() };
            // DeviceName is the instance name only ("T650Ptp" -> ROOT\T650PTP\0000),
            // NOT the "root\xxx" hardware id (ERROR_INVALID_HWID).
            if (!SetupDiCreateDeviceInfo(set, "T650Ptp", ref hidGuid,
                    "T650 Precision Touchpad", IntPtr.Zero, DICD_GENERATE_ID, ref di))
                throw new Win32Exception();
            byte[] hw = System.Text.Encoding.Unicode.GetBytes(hwid + "\0\0");
            if (!SetupDiSetDeviceRegistryProperty(set, ref di, SPDRP_HARDWAREID, hw, (uint)hw.Length))
                throw new Win32Exception();
            if (!SetupDiSetSelectedDevice(set, ref di))
                throw new Win32Exception();
            if (!SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set, ref di))
                throw new Win32Exception();
            ForceUpdate(hwid, infPath);
        } finally { SetupDiDestroyDeviceInfoList(set); }
    }

    /* re-point an existing devnode at THIS inf - pnputil /install keeps the
     * old binding when multiple matching packages sit in the store */
    public static void ForceUpdate(string hwid, string infPath)
    {
        bool reboot;
        if (!UpdateDriverForPlugAndPlayDevices(IntPtr.Zero, hwid, infPath,
                INSTALLFLAG_FORCE, out reboot))
            throw new Win32Exception();
        if (reboot) Console.WriteLine("REBOOT required");
    }
}
'@
Add-Type -TypeDefinition $src -Language CSharp -ReferencedAssemblies System.ComponentModel

$existing = @(Get-PnpDevice -ErrorAction SilentlyContinue |
    Where-Object { $_.InstanceId -like 'ROOT\T650PTP*' })
if ($existing.Count -gt 1) {
    # stale duplicates from earlier installs create competing driver
    # instances that race on the same receiver channels - keep the first
    $existing | Select-Object -Skip 1 | ForEach-Object {
        Write-Host "removing duplicate node $($_.InstanceId)"
        pnputil /remove-device $_.InstanceId | Out-Null
    }
    $existing = @($existing | Select-Object -First 1)
}
if (-not $existing) {
    try {
        pnputil /add-device $hwid $inf 2>$null
        if ($LASTEXITCODE -ne 0) { throw "add-device unsupported" }
        Write-Host "device node created via pnputil"
    } catch {
        Write-Host "pnputil /add-device unavailable -> SetupDi root enumeration"
        [RootEnum]::Create($hwid, (Resolve-Path $inf).Path)
        Write-Host "device node created via SetupDi"
    }
} else {
    Write-Host "device node exists: $($existing[0].InstanceId) - rebinding to new package + restarting"
    [RootEnum]::ForceUpdate($hwid, (Resolve-Path $inf).Path)
    pnputil /restart-device $existing[0].InstanceId 2>$null | Out-Null
    Start-Sleep 2

    # verify the running host actually loaded the new dll; wudfhost can
    # keep the old binary mapped across a plain device restart, so find
    # the host carrying it and recycle that process before enabling again
    $want = (Get-FileHash "$Dist\T650Ptp.dll").Hash
    function Get-StaleHost {
        Get-Process wudfhost -ErrorAction SilentlyContinue | Where-Object {
            $p = $_; $p.Modules | Where-Object {
                $_.ModuleName -like '*T650Ptp*' -and
                (Get-FileHash $_.FileName -ErrorAction SilentlyContinue).Hash -ne $want
            }
        } | Select-Object -First 1
    }
    $stale = Get-StaleHost
    if ($stale) {
        Write-Host "stale driver binary in wudfhost pid $($stale.Id) - recycling host"
        Disable-PnpDevice -InstanceId $existing[0].InstanceId -Confirm:$false -ErrorAction SilentlyContinue
        Start-Sleep 1
        $stale | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep 1
        Enable-PnpDevice -InstanceId $existing[0].InstanceId -Confirm:$false -ErrorAction SilentlyContinue
        Start-Sleep 2
        if (Get-StaleHost) {
            Write-Warning "old driver binary still loaded - a reboot may be required to pick up the new build"
        }
    }
}

# --- disable the cooked-input (mouse) interface of the receiver owning the T650 ---
# With multiple Unifying receivers plugged in, only the one actually paired
# to the T650 must lose its cooked path; disabling the wrong receiver's
# interface kills the other dongle's devices. The driver reports which
# receiver it attached to via the vendor feature report.
if (-not $KeepCooked) {
    $vsrc = @'
using System;
using System.Collections.Generic;
using System.Text;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

public static class VendProbe
{
    [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern IntPtr SetupDiGetClassDevsW(ref Guid ClassGuid, string Enum,
        IntPtr hwndParent, uint Flags);
    [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern bool SetupDiEnumDeviceInterfaces(IntPtr set, IntPtr info,
        ref Guid guid, uint idx, ref SP_DEVICE_INTERFACE_DATA ifd);
    [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern bool SetupDiGetDeviceInterfaceDetailW(IntPtr set,
        ref SP_DEVICE_INTERFACE_DATA ifd, IntPtr detail, uint need,
        out uint outNeed, IntPtr di);
    [DllImport("setupapi.dll", SetLastError=true)]
    static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
    [DllImport("hid.dll", SetLastError=true)]
    static extern void HidD_GetHidGuid(out Guid g);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern SafeFileHandle CreateFileW(string path, uint access,
        uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
    [DllImport("hid.dll", SetLastError=true)]
    static extern bool HidD_GetFeature(SafeFileHandle h, byte[] buf, int len);

    [StructLayout(LayoutKind.Sequential)]
    struct SP_DEVICE_INTERFACE_DATA { public uint cbSize; public Guid ClassGuid;
        public uint Flags; public IntPtr Reserved; }

    public static string Probe(out bool connected)
    {
        connected = false;
        Guid g; HidD_GetHidGuid(out g);
        IntPtr set = SetupDiGetClassDevsW(ref g, null, IntPtr.Zero, 0x12);
        if (set == new IntPtr(-1)) return null;
        try {
            for (uint i = 0; ; i++) {
                var ifd = new SP_DEVICE_INTERFACE_DATA { cbSize = (uint)Marshal.SizeOf<SP_DEVICE_INTERFACE_DATA>() };
                if (!SetupDiEnumDeviceInterfaces(set, IntPtr.Zero, ref g, i, ref ifd)) break;
                uint need; SetupDiGetDeviceInterfaceDetailW(set, ref ifd, IntPtr.Zero, 0, out need, IntPtr.Zero);
                IntPtr buf = Marshal.AllocHGlobal((int)need);
                Marshal.WriteInt32(buf, IntPtr.Size == 8 ? 8 : 5);
                try {
                    if (!SetupDiGetDeviceInterfaceDetailW(set, ref ifd, buf, need, out need, IntPtr.Zero)) continue;
                    string path = Marshal.PtrToStringUni(buf + 4);
                    if (path == null || path.IndexOf("t650ptp&col", StringComparison.OrdinalIgnoreCase) < 0) continue;
                    using (var h = CreateFileW(path, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
                        if (h.IsInvalid) continue;
                        var r = new byte[64]; r[0] = 9;
                        if (!HidD_GetFeature(h, r, 64)) continue;
                        if (Encoding.ASCII.GetString(r, 4, 7) != "T650PTP") continue;
                        connected = r[1] != 0;
                        string key = Encoding.Unicode.GetString(r, 16, 32).TrimEnd('\0');
                        return key;
                    }
                } finally { Marshal.FreeHGlobal(buf); }
            }
        } finally { SetupDiDestroyDeviceInfoList(set); }
        return null;
    }
}
'@
    Add-Type -TypeDefinition $vsrc -Language CSharp

    $rxKey = $null
    $deadline = (Get-Date).AddSeconds(45)   # attach can outlast a cold probe
    do {
        $conn = $false
        $rxKey = [VendProbe]::Probe([ref]$conn)
        if ($rxKey) { break }
        Start-Sleep -Milliseconds 700
    } while ((Get-Date) -lt $deadline)

    if (-not $rxKey) {
        # pad asleep or single-receiver machine: if exactly one C52B
        # receiver exists, its mi_02 instance is still unambiguous
        $all = Get-PnpDevice | Where-Object { $_.InstanceId -like 'HID\VID_046D&PID_C52B&MI_02&COL01\*' }
        $keys = @($all | ForEach-Object { ($_.InstanceId -split '\\')[2] -replace '&\d{4}$','' } | Sort-Object -Unique)
        if ($keys.Count -eq 1) { $rxKey = $keys[0]; Write-Host "single receiver fallback: $rxKey" }
    }

    if (-not $rxKey) {
        Write-Warning "T650 receiver not identified (pad asleep or multiple receivers?)."
        Write-Warning "Cooked interface NOT disabled - touch the pad so it wakes, then rerun:"
        Write-Warning "  .\install.ps1            (re-run is safe)"
    } else {
        # resolve the receiver's composite parent; bail out unless the
        # reported key maps to an actual present MI_02 child interface
        $mi02 = Get-PnpDevice | Where-Object {
            $_.InstanceId -like "HID\VID_046D&PID_C52B&MI_02*$rxKey*" } | Select-Object -First 1
        if (-not $mi02) {
            Write-Warning "mi_02 node for receiver $rxKey not found; cooked interface left enabled"
        } else {
            $iface  = (Get-PnpDeviceProperty -InstanceId $mi02.InstanceId -KeyName DEVPKEY_Device_Parent).Data
            $comp   = (Get-PnpDeviceProperty -InstanceId $iface -KeyName DEVPKEY_Device_Parent).Data
            $children = (Get-PnpDeviceProperty -InstanceId $comp -KeyName DEVPKEY_Device_Children).Data
            $targets = @($children | Where-Object { $_ -like '*&MI_01*' })

            # --- bookkeeping: only WE may disable cooked interfaces ----------
            # Track every interface we disabled so (a) re-runs can restore the
            # old receiver after the T650 is re-paired elsewhere and
            # (b) uninstall can restore exactly our changes.
            $stateFile = 'C:\ProgramData\T650Ptp\cooked-disabled.txt'
            New-Item -ItemType Directory -Force -Path (Split-Path $stateFile) | Out-Null
            $prev = @()
            if (Test-Path $stateFile) {
                $prev = @(Get-Content $stateFile | Where-Object { $_ -match 'MI_01' })
            }
            # restore interfaces we previously disabled that are NOT targets now
            foreach ($id in $prev | Where-Object { $targets -notcontains $_ }) {
                $dev = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue
                if ($dev -and $dev.Status -ne 'OK') {
                    Write-Host "restoring previously disabled $id (no longer the T650 receiver)"
                    Enable-PnpDevice -InstanceId $id -Confirm:$false -ErrorAction SilentlyContinue
                }
            }
            foreach ($id in $targets) {
                $dev = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue
                if ($dev -and $dev.Status -eq 'OK') {
                    Write-Host "disabling cooked interface $id (receiver $rxKey)"
                    Disable-PnpDevice -InstanceId $id -Confirm:$false
                }
            }
            # persist the exact set we are keeping disabled
            $targets | Set-Content $stateFile
            if (-not $targets) { Write-Host "no MI_01 interface under $comp (already disabled?)" }
        }
    }
}

Write-Host ""
Write-Host "Installed. Next:"
Write-Host "  python probe\verify.py        - confirm HID collections"
Write-Host "  python probe\feeder.py circle - inject test gesture"
Write-Host "  Get-Content C:\ProgramData\T650Ptp\driver.log -Wait"
