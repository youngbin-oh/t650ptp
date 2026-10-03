"""Feeder/diagnostic tool for the virtual T650 PTP device.

Talks to the vendor control collection (RID_VENDOR=9, usage page 0xFF42)
of the installed virtual device.  Commands:

    status           -> read driver status feature report
    tap              -> inject a quick 1-finger tap at center
    circle [sec]     -> animate a finger circling for N seconds
    two              -> 2-finger vertical scroll gesture
    zeros            -> flush empty frame (release all contacts)

Injection payload (feature/output report, 64B):
    [0]=9 (RID_VENDOR) [1]=0x01 (inject) [2..51]=50B PTP input report
"""
import hid, sys, time, math, struct

VID, PID = 0x1209, 0xC650
VENDOR_UPAGE = 0xFF42
RID_VENDOR = 9
PTP_LEN = 50


def open_vendor():
    for d in hid.enumerate(VID, PID):
        if d.get("usage_page") == VENDOR_UPAGE:
            dev = hid.device()
            dev.open_path(d["path"])
            return dev
    return None


_T0 = time.monotonic()


def ptp_report(slots, button=0, scantime=None):
    """slots: list of up to 5 tuples (id, x, y) or None entries."""
    if scantime is None:
        scantime = int((time.monotonic() - _T0) * 10000) & 0xFFFF  # 100us units
    buf = bytearray(PTP_LEN)
    buf[0] = 5  # RID_TOUCH_INPUT
    count = 0
    for i in range(5):
        b = 1 + i * 9
        if i < len(slots) and slots[i]:
            fid, x, y = slots[i]
            buf[b] = 0x03  # conf|tip
            struct.pack_into("<I", buf, b + 1, fid)
            struct.pack_into("<H", buf, b + 5, x)
            struct.pack_into("<H", buf, b + 7, y)
            count += 1
    struct.pack_into("<H", buf, 46, scantime & 0xFFFF)
    buf[48] = count
    buf[49] = button
    return bytes(buf)


def inject(dev, ptp, tries=3):
    pkt = bytearray(64)
    pkt[0] = RID_VENDOR
    pkt[1] = 0x01
    pkt[2:2 + PTP_LEN] = ptp
    for _ in range(tries):
        if dev.write(bytes(pkt)) >= 0:
            return True
        time.sleep(0.01)
    return False


def status(dev):
    rep = dev.get_feature_report(RID_VENDOR, 65)
    print("status:", bytes(rep[:16]).hex(" "), rep[1:5])
    return rep


def main():
    dev = open_vendor()
    if not dev:
        print("vendor collection not found - is T650Ptp installed?")
        print("devices matching VID/PID:")
        for d in hid.enumerate(VID, PID):
            print(" ", d.get("path"), "upage=%04x" % d.get("usage_page", 0))
        return 1
    print("vendor device open:", dev.get_manufacturer_string())

    cmd = sys.argv[1] if len(sys.argv) > 1 else "status"

    if cmd == "status":
        status(dev)
        return 0

    if cmd == "tap":
        inject(dev, ptp_report([(1, 1416, 1181)]))
        time.sleep(0.08)
        inject(dev, ptp_report([]))
        print("tap injected")
        return 0

    if cmd == "circle":
        dur = float(sys.argv[2]) if len(sys.argv) > 2 else 3.0
        cx, cy, r = 1416, 1181, 700
        t0 = time.time()
        n = 0
        while time.time() - t0 < dur:
            a = (time.time() - t0) * 2 * math.pi / 1.5
            x = int(cx + r * math.cos(a))
            y = int(cy + r * math.sin(a))
            inject(dev, ptp_report([(1, x, y)]))
            n += 1
            time.sleep(1 / 60)
        inject(dev, ptp_report([]))
        print(f"circle done, {n} frames")
        return 0

    if cmd == "two":
        y = 800
        while y < 1600:
            inject(dev, ptp_report([(1, 1000, y), (2, 1800, y)]))
            y += 40
            time.sleep(0.016)
        inject(dev, ptp_report([]))
        print("two-finger done")
        return 0

    if cmd == "zeros":
        inject(dev, ptp_report([]))
        print("flush")
        return 0

    print(__doc__)
    return 1


if __name__ == "__main__":
    sys.exit(main())
