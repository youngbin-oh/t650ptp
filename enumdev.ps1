#requires -RunAsAdministrator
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

    static void Check(bool ok, string step) {
        if (!ok) { int e = Marshal.GetLastWin32Error(); Console.WriteLine(step + " FAIL 0x" + e.ToString("x8") + " " + new Win32Exception(e).Message); throw new Win32Exception(e); }
        Console.WriteLine(step + " ok");
    }

    public static void Create(string hwid, string instName, string infPath)
    {
        Guid hidGuid = new Guid("745a17a0-74d3-11d0-b6fe-00a0c90f57da");
        IntPtr set = SetupDiCreateDeviceInfoList(ref hidGuid, IntPtr.Zero);
        if (set == new IntPtr(-1)) { int e = Marshal.GetLastWin32Error(); Console.WriteLine("CreateList fail 0x" + e.ToString("x8")); return; }
        try {
            var di = new SP_DEVINFO_DATA { cbSize = (uint)Marshal.SizeOf<SP_DEVINFO_DATA>() };
            Check(SetupDiCreateDeviceInfo(set, instName, ref hidGuid,
                    "T650 Precision Touchpad", IntPtr.Zero, DICD_GENERATE_ID, ref di), "CreateInfo");
            byte[] hw = System.Text.Encoding.Unicode.GetBytes(hwid + "\0\0");
            Check(SetupDiSetDeviceRegistryProperty(set, ref di, SPDRP_HARDWAREID, hw, (uint)hw.Length), "SetHwid");
            Check(SetupDiSetSelectedDevice(set, ref di), "SetSelected");
            Check(SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set, ref di), "Register");
            bool reboot;
            Check(UpdateDriverForPlugAndPlayDevices(IntPtr.Zero, hwid, infPath,
                    0x1, out reboot), "UpdateDriver");
            Console.WriteLine("reboot=" + reboot);
        } finally { SetupDiDestroyDeviceInfoList(set); }
    }
}
'@
Add-Type -TypeDefinition $src -Language CSharp -ReferencedAssemblies System.ComponentModel
$inf = (Resolve-Path "$PSScriptRoot\dist\t650ptp.inf").Path
try { [RootEnum]::Create('root\T650Ptp', 'T650Ptp', $inf) } catch { }
