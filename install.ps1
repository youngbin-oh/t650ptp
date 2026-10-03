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
    [switch]$TestSigning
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
if ($LASTEXITCODE -ne 0) { throw "pnputil /add-driver failed (signature? rerun with -TestSigning after SB off)" }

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
            bool reboot;
            if (!UpdateDriverForPlugAndPlayDevices(IntPtr.Zero, hwid, infPath,
                    INSTALLFLAG_FORCE, out reboot))
                throw new Win32Exception();
            if (reboot) Console.WriteLine("REBOOT required");
        } finally { SetupDiDestroyDeviceInfoList(set); }
    }
}
'@
Add-Type -TypeDefinition $src -Language CSharp -ReferencedAssemblies System.ComponentModel

try {
    pnputil /add-device $hwid $inf 2>$null
    if ($LASTEXITCODE -ne 0) { throw "add-device unsupported" }
    Write-Host "device node created via pnputil"
} catch {
    Write-Host "pnputil /add-device unavailable -> SetupDi root enumeration"
    [RootEnum]::Create($hwid, (Resolve-Path $inf).Path)
    Write-Host "device node created via SetupDi"
}

Write-Host ""
Write-Host "Installed. Next:"
Write-Host "  python probe\verify.py        - confirm HID collections"
Write-Host "  python probe\feeder.py circle - inject test gesture"
Write-Host "  Get-Content C:\ProgramData\T650Ptp\driver.log -Wait"
