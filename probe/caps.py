import ctypes, hid
from ctypes import wintypes

k32 = ctypes.windll.kernel32
hidd = ctypes.windll.hid
ntdll = ctypes.windll.ntdll

class HIDP_CAPS(ctypes.Structure):
    _fields_ = [
        ("Usage", wintypes.USHORT), ("UsagePage", wintypes.USHORT),
        ("InputReportByteLength", wintypes.USHORT),
        ("OutputReportByteLength", wintypes.USHORT),
        ("FeatureReportByteLength", wintypes.USHORT),
        ("Reserved", wintypes.USHORT * 17),
        ("NumberLinkCollectionNodes", wintypes.USHORT),
        ("NumberInputButtonCaps", wintypes.USHORT),
        ("NumberInputValueCaps", wintypes.USHORT),
        ("NumberInputDataIndices", wintypes.USHORT),
        ("NumberOutputButtonCaps", wintypes.USHORT),
        ("NumberOutputValueCaps", wintypes.USHORT),
        ("NumberOutputDataIndices", wintypes.USHORT),
        ("NumberFeatureButtonCaps", wintypes.USHORT),
        ("NumberFeatureValueCaps", wintypes.USHORT),
        ("NumberFeatureDataIndices", wintypes.USHORT),
    ]

GENERIC_RW = 0xC0000000
INVALID = wintypes.HANDLE(-1).value

def caps_for(path):
    h = k32.CreateFileW(path, GENERIC_RW, 7, None, 3, 0, None)
    if h == INVALID:
        return None
    pp = ctypes.c_void_p()
    if not hidd.HidD_GetPreparsedData(wintypes.HANDLE(h), ctypes.byref(pp)):
        k32.CloseHandle(h); return None
    c = HIDP_CAPS()
    r = hidd.HidP_GetCaps(pp, ctypes.byref(c))
    hidd.HidD_FreePreparsedData(pp)
    k32.CloseHandle(h)
    return c if r == 0x110000 else None  # HIDP_STATUS_SUCCESS

for d in hid.enumerate(0x046D, 0xC52B):
    if d["usage_page"] not in (0xFF00, 0xFFBC):
        continue
    c = caps_for(d["path"])
    tag = d["path"].decode().split("#")[1]
    if c:
        print(f"{tag}: in={c.InputReportByteLength}B out={c.OutputReportByteLength}B "
              f"feat={c.FeatureReportByteLength}B outvals={c.NumberOutputValueCaps} "
              f"featvals={c.NumberFeatureValueCaps}")
    else:
        print(f"{tag}: caps failed")

# Also T650-era receivers might expose report ids via value caps.
