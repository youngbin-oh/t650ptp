"""Post-install verification: enumerate virtual T650 PTP collections."""
import hid, sys

VID, PID = 0x1209, 0xC650

def main():
    devs = hid.enumerate(VID, PID)
    if not devs:
        print("no T650Ptp HID collections found - driver not running?")
        return 1
    print(f"{len(devs)} collection(s):")
    for d in devs:
        print(f"  upage={d.get('usage_page', 0):#06x} usage={d.get('usage', 0):#06x} "
              f"if={d.get('interface_number', '?')} {d.get('path', b'').decode(errors='replace')[:80]}")
    touch = [d for d in devs if d.get("usage_page") == 0x0D and d.get("usage") == 0x05]
    cfg = [d for d in devs if d.get("usage_page") == 0x0D and d.get("usage") == 0x0E]
    vendor = [d for d in devs if d.get("usage_page") == 0xFF42]
    print()
    print("touch pad collection (0x0D/0x05):", "OK" if touch else "MISSING")
    print("config collection (0x0D/0x0E):  ", "OK" if cfg else "MISSING")
    print("vendor collection (0xFF42):     ", "OK" if vendor else "MISSING")
    if touch and cfg:
        print("\nPTP collections present. Windows Settings should list the touchpad.")
        return 0
    return 1

if __name__ == "__main__":
    sys.exit(main())
