import hid, time

PING = bytes([0x10, 0xFF, 0x00, 0x11, 0, 0, 0x5A])

for d in hid.enumerate(0x046D, 0xC52B):
    if d["usage_page"] != 0xFF00:
        continue
    path = d["path"]
    print(f"=== {d['usage_page']:04x}/{d['usage']:04x} {path.decode().split('#')[1]}")
    dev = hid.device()
    try:
        dev.open_path(path)
    except Exception as e:
        print(f"  open fail: {e}")
        continue
    for mode in ("write", "feature"):
        try:
            if mode == "write":
                n = dev.write(PING)
            else:
                n = dev.send_feature_report(PING)
            print(f"  {mode}: wrote {n} bytes")
        except Exception as e:
            print(f"  {mode} fail: {e}")
            continue
        t0 = time.time()
        while time.time() - t0 < 1.2:
            r = dev.read(64, timeout_ms=300)
            if r:
                print(f"    rx {len(r)}B: {bytes(r).hex()}")
    dev.close()
