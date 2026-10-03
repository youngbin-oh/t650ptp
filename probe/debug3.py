import ctypes, hid, time
from ctypes import wintypes

k32 = ctypes.windll.kernel32
hid_dll = ctypes.windll.hid

IOCTL_HID_GET_REPORT_DESCRIPTOR = 0x000B0007  # FILE_DEVICE_KEYBOARD,1,NEITHER,ANY
IOCTL_HID_SET_OUTPUT_REPORT     = 0x000B0033  # func 12
IOCTL_HID_GET_INPUT_REPORT      = 0x000B0027  # func 9? (9<<2|3=0x27)
GENERIC_RW = 0xC0000000
OPEN_EXISTING = 3
FILE_FLAG_OVERLAPPED = 0x40000000
INVALID = wintypes.HANDLE(-1).value

class OVERLAPPED(ctypes.Structure):
    _fields_ = [("Internal", ctypes.c_void_p),
                ("InternalHigh", ctypes.c_void_p),
                ("Offset", wintypes.DWORD),
                ("OffsetHigh", wintypes.DWORD),
                ("hEvent", wintypes.HANDLE)]

def open_dev(path):
    h = k32.CreateFileW(path, GENERIC_RW, 7, None, OPEN_EXISTING,
                        FILE_FLAG_OVERLAPPED, None)
    if h == INVALID:
        raise OSError(ctypes.get_last_error())
    return h

def ioctl(h, code, inbuf=b"", outlen=4096):
    out = (ctypes.c_ubyte * outlen)()
    ib = (ctypes.c_ubyte * len(inbuf))(*inbuf) if inbuf else None
    ret = wintypes.DWORD(0)
    ov = OVERLAPPED()
    ov.hEvent = k32.CreateEventW(None, True, False, None)
    ok = k32.DeviceIoControl(h, code, ib, len(inbuf) if ib else 0,
                             out, outlen, ctypes.byref(ret), ctypes.byref(ov))
    if not ok and ctypes.get_last_error() == 997:  # IO_PENDING
        k32.WaitForSingleObject(ov.hEvent, 3000)
        ok = k32.GetOverlappedResult(h, ctypes.byref(ov), ctypes.byref(ret), True)
    k32.CloseHandle(ov.hEvent)
    return bytes(out[:ret.value]) if ok else None

path = None
for d in hid.enumerate(0x046D, 0xC52B):
    if d["usage_page"] == 0xFF00 and d["usage"] == 1:
        path = d["path"]

# also grab ERGO touchpad paths for descriptor dump
ergo = [d["path"] for d in hid.enumerate(0x044E, 0x1218)]

h = open_dev(path)
desc = ioctl(h, IOCTL_HID_GET_REPORT_DESCRIPTOR)
if desc:
    print(f"DJ collection report descriptor ({len(desc)}B):")
    print("  " + " ".join(f"{b:02x}" for b in desc))
k32.CloseHandle(h)

for p in ergo:
    h = open_dev(p)
    d = ioctl(h, IOCTL_HID_GET_REPORT_DESCRIPTOR)
    tag = p.decode().split('#')[1]
    print(f"\n{tag} descriptor ({len(d) if d else 0}B):")
    if d:
        print("  " + " ".join(f"{b:02x}" for b in d))
    k32.CloseHandle(h)

# try SET_OUTPUT_REPORT with a long FAP ping to dev4 and to receiver
import hid as hidmod
dev = hidmod.device(); dev.open_path(path)
h = open_dev(path)

ping_long = bytes([0x11, 4, 0x00, 0x11, 0, 0, 0x5A]) + bytes(13)
res = ioctl(h, IOCTL_HID_SET_OUTPUT_REPORT, ping_long)
print(f"\nSET_OUTPUT_REPORT dev4 ping: {'ok' if res is not None else 'fail'}")
t0 = time.time()
while time.time() - t0 < 3:
    r = dev.read(64, timeout_ms=400)
    if r:
        print("  rx:", bytes(r).hex())

# same to dev3
ping3 = bytes([0x11, 3, 0x00, 0x11, 0, 0, 0x5A]) + bytes(13)
ioctl(h, IOCTL_HID_SET_OUTPUT_REPORT, ping3)
print("SET_OUTPUT_REPORT dev3 ping sent")
t0 = time.time()
while time.time() - t0 < 3:
    r = dev.read(64, timeout_ms=400)
    if r:
        print("  rx:", bytes(r).hex())

k32.CloseHandle(h); dev.close()
