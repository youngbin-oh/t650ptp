$src = @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
public static class R
{
    [StructLayout(LayoutKind.Sequential)] struct D { public uint cb; public Guid g; public uint i; public IntPtr r; }
    [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true, EntryPoint="SetupDiCreateDeviceInfoList")] static extern IntPtr L(ref Guid g, IntPtr h);
    [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool SetupDiCreateDeviceInfo(IntPtr s, string n, ref Guid g, string d, IntPtr h, uint f, ref D di);
    [DllImport("setupapi.dll", SetLastError=true)] static extern bool SetupDiDestroyDeviceInfoList(IntPtr s);
    public static void T(string n, uint flags){
        Guid g=new Guid("745a17a0-74d3-11d0-b6fe-00a0c90f57da");
        IntPtr s=L(ref g,IntPtr.Zero);
        if(s==new IntPtr(-1)){Console.WriteLine("L fail 0x"+Marshal.GetLastWin32Error().ToString("x8"));return;}
        var di=new D{cb=(uint)Marshal.SizeOf<D>()};
        bool ok=SetupDiCreateDeviceInfo(s,n,ref g,null,IntPtr.Zero,flags,ref di);
        int e=Marshal.GetLastWin32Error();
        Console.WriteLine((n+" flags="+flags).PadRight(30)+" -> "+(ok?"OK inst=0x"+di.i.ToString("x8"):"0x"+e.ToString("x8")+" "+new Win32Exception(e).Message));
        SetupDiDestroyDeviceInfoList(s);
    }
}
'@
Add-Type $src -ReferencedAssemblies System.ComponentModel
[R]::T('root\T650Ptp', 1)
[R]::T('ROOT\T650Ptp', 1)
[R]::T('T650Ptp', 1)
[R]::T('root\swenum', 1)
[R]::T('root\T650Ptp', 0)
