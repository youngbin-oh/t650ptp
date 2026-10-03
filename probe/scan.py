import hidpp

def main():
    for short_p, long_p, vlong_p in hidpp.find_dj_paths():
        print(f"=== receiver {short_p.decode().split('#')[1]}")
        pp = hidpp.Hidpp(short_p, long_p, vlong_p)
        try:
            for idx in range(1, 7):
                v = pp.ping(idx, timeout_ms=1500, retries=1)
                if v is None:
                    print(f"  dev {idx}: no ping reply")
                    continue
                print(f"  dev {idx}: HID++ {v[0]}.{v[1]}")
                ni = hidpp.get_feature(pp, idx, 0x0005)
                if ni:
                    print(f"      name: {hidpp.get_device_name(pp, idx, ni)}")
                ti = hidpp.get_feature(pp, idx, 0x6100)
                if ti:
                    print(f"      TOUCHPAD_RAW_XY index=0x{ti:02x}  <<< WTP")
        finally:
            pp.close()

if __name__ == "__main__":
    main()
