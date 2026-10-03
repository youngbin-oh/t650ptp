import ctypes, hid, time
from ctypes import wintypes

k32 = ctypes.WinDLL('kernel32', use_last_error=True)
hidd = ctypes.WinDLL('hid', use_last_error=True)

GENERIC_RW = 0xC0000000

def open_dev(path):
    if isinstance(path, bytes):
        path = path.decode()
    h = k32.CreateFileW(path, GENERIC_RW, 7, None, 3, 0, None)
    if h == wintypes.HANDLE(-1).value:
        print(f"  CreateFile err {ctypes.get_last_error()}")
        return None
    return h

class HIDP_CAPS(ctypes.Structure):
    _fields_ = [(n, wintypes.USHORT) for n in (
        "Usage","UsagePage","InputReportByteLength","OutputReportByteLength",
        "FeatureReportByteLength")] + [("Reserved", wintypes.USHORT*17)] + [
        (n, wintypes.USHORT) for n in (
        "NumberLinkCollectionNodes","NumberInputButtonCaps","NumberInputValueCaps",
        "NumberInputDataIndices","NumberOutputButtonCaps","NumberOutputValueCaps",
        "NumberOutputDataIndices","NumberFeatureButtonCaps","NumberFeatureValueCaps",
        "NumberFeatureDataIndices")]

def caps(h):
    pp = ctypes.c_void_p()
    if not hidd.HidD_GetPreparsedData(wintypes.HANDLE(h), ctypes.byref(pp)):
        print("  preparsed fail", ctypes.get_last_error()); return
    c = HIDP_CAPS()
    r = hidd.HidP_GetCaps(pp, ctypes.byref(c))
    hidd.HidD_FreePreparsedData(pp)
    print(f"  caps ret={hex(r)} in={c.InputReportByteLength} out={c.OutputReportByteLength} feat={c.FeatureReportByteLength} "
          f"outBtn={c.NumberOutputButtonCaps} outVal={c.NumberOutputValueCaps} featVal={c.NumberFeatureValueCaps}")

def set_output(h, buf):
    b = (ctypes.c_ubyte * len(buf))(*buf)
    ok = hidd.HidD_SetOutputReport(wintypes.HANDLE(h), b, len(buf))
    print(f"  SetOutputReport -> {bool(ok)} err={ctypes.get_last_error()}")
    return ok

paths = {d["usage"]: d["path"] for d in hid.enumerate(0x046D, 0xC52B)
         if d["usage_page"] == 0xFF00}
p1 = paths.get(1)
h = open_dev(p1)
print("Col01 caps:")
caps(h)

# FAP ping to dev indexes via SetOutputReport long report
dev = hid.device(); dev.open_path(p1)

for idx in (1, 2, 3, 4, 5, 6):
    ping = bytes([0x11, idx, 0x00, 0x11, 0, 0, 0x5A]) + bytes(13)
    set_output(h, ping)
    t0 = time.time()
    while time.time() - t0 < 1.0:
        r = dev.read(64, timeout_ms=250)
        if r:
            print(f"    rx: {bytes(r).hex()}")

dev.close(); k32.CloseHandle(h)

# dump ERGO descriptors via HidP caps too
print("\nERGO/Alps collections:")
for d in hid.enumerate(0x044E, 0x1218):
    h = open_dev(d["path"])
    if h:
        print(f"  {d['path'].decode().split('#')[1]} upage={d['usage_page']:04x} usage={d['usage']:04x}")
        caps(h)
        k32.CloseHandle(h)
