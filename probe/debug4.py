import ctypes, hid, time
from ctypes import wintypes

k32 = ctypes.windll.kernel32
hid_dll = ctypes.windll.hid

GENERIC_RW = 0xC0000000
OPEN_EXISTING = 3
INVALID = wintypes.HANDLE(-1).value

def open_dev(path):
    h = k32.CreateFileW(path, GENERIC_RW, 7, None, OPEN_EXISTING, 0, None)
    if h == INVALID:
        raise OSError(ctypes.get_last_error())
    return h

path = None
for d in hid.enumerate(0x046D, 0xC52B):
    if d["usage_page"] == 0xFF00 and d["usage"] == 1:
        path = d["path"]

h = open_dev(path)
dev = hid.device(); dev.open_path(path)

def drain(label, secs=2.5):
    t0 = time.time()
    while time.time() - t0 < secs:
        r = dev.read(64, timeout_ms=400)
        if r:
            print(f"  {label} rx {len(r)}B: {bytes(r).hex()}")

def set_output(buf):
    b = (ctypes.c_ubyte * len(buf))(*buf)
    ok = hid_dll.HidD_SetOutputReport(wintypes.HANDLE(h), b, len(buf))
    print(f"  SetOutputReport {buf[:4].hex()}.. -> {bool(ok)}")
    return ok

# FAP ping to dev3 and dev4 via SET_REPORT OUTPUT (long report)
for idx in (3, 4):
    ping = bytes([0x11, idx, 0x00, 0x11, 0, 0, 0x5A]) + bytes(13)
    print(f"ping dev{idx} (long, SetOutputReport):")
    set_output(ping)
    drain(f"dev{idx}", 3.0)

# short ping to dev4 via write for comparison
print("ping dev4 (short, write):")
n = dev.write(bytes([0x10, 4, 0x00, 0x11, 0, 0, 0x5A]))
print(f"  write -> {n}")
drain("dev4", 3.0)

k32.CloseHandle(h); dev.close()
