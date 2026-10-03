"""User-mode bridge: T650 raw frames -> injected PTP input reports.

Fallback path: if the UMDF driver cannot open the receiver's vendor
collections (security context limits), run this as the logged-in user.
It performs the same protocol init as the driver and pushes complete PTP
input reports through the vendor control report (RID 6, cmd 0x01).

Requires: pip install hidapi ; the T650Ptp driver already installed.
"""
import sys, time, struct
import hid

sys.path.insert(0, "../probe")
import hidpp  # noqa: E402  (probe/hidpp.py)

VID, PID = 0x1209, 0xC650
RID_VENDOR = 9
PTP_LEN = 30
MAX_SLOTS = 5
FEAT_RAW_XY = 0x6100
X_LOGICAL_MAX = 2832
Y_LOGICAL_MAX = 2364


def open_vendor():
    for d in hid.enumerate(VID, PID):
        if d.get("usage_page") == 0xFF42:
            dev = hid.device()
            dev.open_path(d["path"])
            return dev
    return None


def inject(dev, ptp):
    pkt = bytearray(64)
    pkt[0] = RID_VENDOR
    pkt[1] = 0x01
    pkt[2:2 + PTP_LEN] = ptp
    dev.write(bytes(pkt))


class SlotMap:
    """stable PTP slot per finger id"""
    def __init__(self):
        self.owner = [0] * MAX_SLOTS
        self.last = [(0, 0)] * MAX_SLOTS

    def build_report(self, contacts, button, scantime=0):
        seen = [False] * MAX_SLOTS
        for c in contacts:
            fid = c["id"]
            s = next((i for i in range(MAX_SLOTS) if self.owner[i] == fid), -1)
            if s < 0:
                s = next((i for i in range(MAX_SLOTS) if not self.owner[i]), -1)
                if s < 0:
                    continue
                self.owner[s] = fid
            seen[s] = True
        buf = bytearray(PTP_LEN)
        buf[0] = 1
        for s in range(MAX_SLOTS):
            b = 1 + s * 5
            fid = self.owner[s]
            hit = fid and seen[s] and next(
                (c for c in contacts if c["id"] == fid), None)
            if hit:
                x = min(hit["x"], X_LOGICAL_MAX)
                y = min(Y_LOGICAL_MAX - hit["y"], Y_LOGICAL_MAX)
                buf[b] = 0x03 | (fid << 2)
                struct.pack_into("<H", buf, b + 1, x)
                struct.pack_into("<H", buf, b + 3, y)
                self.last[s] = (x, y)
            else:
                buf[b] = (fid << 2)
                if fid:
                    self.owner[s] = 0
                x, y = self.last[s]
                struct.pack_into("<H", buf, b + 1, x)
                struct.pack_into("<H", buf, b + 3, y)
        struct.pack_into("<H", buf, 26, scantime & 0xFFFF)
        buf[28] = len(contacts)
        buf[29] = button
        return bytes(buf)


def decode_and_collect(p16, active):
    """Update `active` dict fid->finger for this packet; return
    (emit, contacts_list, button)."""
    eof = p16[8] & 1
    fc = p16[15] & 0x0F
    button = (p16[8] >> 2) & 1
    if fc:
        for base in (2, 9):
            b = p16[base:base + 7]
            fid = b[6] >> 4
            if not fid or (b[0] >> 6):
                continue
            f = {
                "id": fid,
                "status": b[2] >> 6,
                "x": ((b[0] & 0x3F) << 8) | b[1],
                "y": ((b[2] & 0x3F) << 8) | b[3],
                "z": b[4], "area": b[5],
            }
            if f["status"]:
                active[fid] = f
            else:
                active.pop(fid, None)
    if eof or fc <= 2:
        out = [v for v in active.values() if v["status"]][:MAX_SLOTS]
        active.clear()
        return True, out, button
    return False, None, button


def get_raw_info(pp, idx, fidx):
    st, r = pp.fap(idx, fidx, 0x00)
    if st != "ok":
        return None
    p = r[4:]
    return {"x": p[0] << 8 | p[1], "y": p[2] << 8 | p[3],
            "contacts": p[7], "origin": p[8]}


def main():
    bridge = open_vendor()
    if not bridge:
        print("virtual T650Ptp vendor collection not found; install driver first")
        return 1
    print("bridge device open")

    slot = SlotMap()
    while True:
        receivers = hidpp.find_dj_paths()
        if not receivers:
            print("no receiver; retrying in 3s")
            time.sleep(3)
            continue
        for short_p, long_p, vlong_p in receivers:
            pp = hidpp.Hidpp(short_p, long_p, vlong_p)
            try:
                idx = fidx = None
                for i in range(1, 7):
                    t = hidpp.get_feature(pp, i, FEAT_RAW_XY)
                    if t:
                        idx, fidx = i, t
                        break
                if idx is None:
                    pp.close()
                    continue
                info = get_raw_info(pp, idx, fidx)
                print(f"T650 idx={idx} feat={fidx:#x} info={info}")
                st = pp.fap(idx, fidx, 0x02, [0x05])
                if st[0] != "ok":
                    print("raw enable failed", st)
                    pp.close()
                    continue
                print("raw mode ON - bridging...")

                active = {}
                need_reinit = [False]
                def on_report(r):
                    if len(r) >= 20 and r[0] == 0x11 and r[1] == idx \
                            and r[2] == fidx and (r[3] >> 4) == 0:
                        emit, contacts, btn = decode_and_collect(
                            list(r[4:20]), active)
                        if emit:
                            inject(bridge, slot.build_report(contacts, btn))
                    elif len(r) > 3 and r[2] in (0x40, 0x41):
                        need_reinit[0] = True

                pp.listeners.append(on_report)
                while not need_reinit[0]:
                    time.sleep(0.25)
            finally:
                pp.close()
        time.sleep(3)


if __name__ == "__main__":
    sys.exit(main())
