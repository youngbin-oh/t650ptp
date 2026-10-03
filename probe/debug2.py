import hid, time

def dump_all(path, send=None, secs=4.0, label=""):
    dev = hid.device()
    dev.open_path(path)
    print(f"--- {label}")
    if send is not None:
        n = dev.write(send)
        print(f"    tx {n}B: {send.hex()}")
    t0 = time.time()
    while time.time() - t0 < secs:
        r = dev.read(64, timeout_ms=400)
        if r:
            print(f"    rx {len(r)}B: {bytes(r).hex()}")
    dev.close()

path = None
for d in hid.enumerate(0x046D, 0xC52B):
    if d["usage_page"] == 0xFF00 and d["usage"] == 1:
        path = d["path"]
assert path, "no DJ channel"

# 1) passive listen first (any async traffic?)
dump_all(path, None, 2.0, "passive listen 2s")

# 2) ping dev4 raw dump
dump_all(path, bytes([0x10, 4, 0x00, 0x11, 0, 0, 0x5A]), 3.0, "ping dev4")

# 3) ping dev4 as LONG report (FAP framing)
dump_all(path, bytes([0x11, 4, 0x00, 0x11, 0, 0, 0x5A]) + bytes(13), 3.0,
         "ping dev4 long")

# 4) also ping dev3 (connected bit) long-form
dump_all(path, bytes([0x11, 3, 0x00, 0x11, 0, 0, 0x5A]) + bytes(13), 3.0,
         "ping dev3 long")
