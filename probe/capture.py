import sys, time
import hidpp

FEAT_RAW_XY = 0x6100

def get_raw_info(pp, idx, fidx):
    st, r = pp.fap(idx, fidx, 0x00)
    if st != "ok":
        print("raw info fail", st, r)
        return None
    p = r[4:]
    info = {
        "x_size": (p[0] << 8) | p[1],
        "y_size": (p[2] << 8) | p[3],
        "z_range": p[4],
        "area_range": p[5],
        "timestamp_unit": p[6],
        "maxcontacts": p[7],
        "origin": p[8],
        "res_dpi": (p[13] << 8) | p[14],
    }
    return info

def set_raw(pp, idx, fidx, on=True, enhanced=True):
    params = (1 if on else 0) | (0x04 if enhanced else 0)
    st, r = pp.fap(idx, fidx, 0x02, [params])
    return st

def decode_frame(p):
    """p = params[16] after [rid,dev,feat,sub]. Returns dict."""
    f = {
        "eof": p[8] & 1, "spurious": (p[8] >> 1) & 1, "button": (p[8] >> 2) & 1,
        "finger_count": p[15] & 0x0F,
        "fingers": [],
    }
    for base in (2, 9):
        b = p[base:base + 7]
        f["fingers"].append({
            "type": b[0] >> 6,
            "status": b[2] >> 6,
            "x": ((b[0] & 0x3F) << 8) | b[1],
            "y": ((b[2] & 0x3F) << 8) | b[3],
            "z": b[4], "area": b[5], "id": b[6] >> 4,
        })
    return f

def main():
    dur = float(sys.argv[1]) if len(sys.argv) > 1 else 60
    for short_p, long_p, vlong_p in hidpp.find_dj_paths():
        pp = hidpp.Hidpp(short_p, long_p, vlong_p)
        try:
            idx, fidx = None, None
            for i in range(1, 7):
                ti = hidpp.get_feature(pp, i, FEAT_RAW_XY)
                if ti:
                    idx, fidx = i, ti
                    break
            if idx is None:
                continue
            print(f"receiver {short_p.decode().split('#')[1]}: T650 idx={idx} feat={fidx:#x}")
            info = get_raw_info(pp, idx, fidx)
            print("raw info:", info)
            st = set_raw(pp, idx, fidx, True, True)
            print("set_raw:", st)

            frames = []
            def on_report(r):
                if r[0] == 0x11 and r[1] == idx and r[2] == fidx and r[3] == 0x00:
                    fr = decode_frame(r[4:])
                    frames.append(fr)
                    print("  RAW", {k: v for k, v in fr.items() if k != "fingers"},
                          [f"{f['id']}:{f['status']}({f['x']},{f['y']})z{f['z']}a{f['area']}t{f['type']}" for f in fr["fingers"]])
                else:
                    print("  evt:", r.hex())
            pp.listeners.append(on_report)
            print(f"listening {dur}s - touch the pad")
            t0 = time.time()
            while time.time() - t0 < dur:
                time.sleep(0.2)
            print(f"{len(frames)} raw reports")
            # disable raw mode on exit
            set_raw(pp, idx, fidx, False)
        finally:
            pp.close()

if __name__ == "__main__":
    main()
