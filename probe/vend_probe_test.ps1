$vsrc = @'
using System;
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
                    Console.WriteLine("path: " + path);
                    using (var h = CreateFileW(path, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero)) {
                        if (h.IsInvalid) { Console.WriteLine("  open fail " + Marshal.GetLastWin32Error()); continue; }
                        var r = new byte[64]; r[0] = 9;
                        if (!HidD_GetFeature(h, r, 64)) { Console.WriteLine("  getfeature fail " + Marshal.GetLastWin32Error()); continue; }
                        Console.WriteLine("  buf: " + BitConverter.ToString(r, 0, 20));
                        if (Encoding.ASCII.GetString(r, 4, 7) != "T650PTP") continue;
                        connected = r[1] != 0;
                        return Encoding.Unicode.GetString(r, 16, 32).TrimEnd('\0');
                    }
                } finally { Marshal.FreeHGlobal(buf); }
            }
        } finally { SetupDiDestroyDeviceInfoList(set); }
        return null;
    }
}
'@
Add-Type -TypeDefinition $vsrc -Language CSharp
$conn = $false
$key = [VendProbe]::Probe([ref]$conn)
Write-Host "connected=$conn key=[$key]"
