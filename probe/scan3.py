import hidpp

PING = lambda idx: bytes([0x10, idx, 0x00, 0x10 | hidpp.SW_ID, 0, 0, 0x5A])

def main():
    chans = hidpp.find_dj_channels()
    for ch in chans:
        tag = ch.path.decode().split('#')[1]
        if 'Col01' not in tag:
            continue
        print(f"=== {tag}")
        for i in range(6):
            for sub in (0x20 + i, 0x30 + i, 0x40 + i):
                st, r = ch.rap(0xFF, 0x83, 0xB5, [sub], ) if hasattr(ch,'rap') else (None,None)
                # use long-timeout command
                buf = bytes([0x10, 0xFF, 0x83, 0xB5, sub, 0, 0])
                st, r = ch.command(buf, timeout_ms=3000, retries=1)
                if st == "ok":
                    payload = bytes(r[4:])
                    print(f"  B5[{sub:02x}]: {payload.hex()}  ascii={payload!r}")
                else:
                    print(f"  B5[{sub:02x}]: {st} {r if isinstance(r,int) else ''}")
        # ping with generous timeout
        for idx in range(1, 7):
            st, r = ch.command(PING(idx), timeout_ms=3000, retries=1)
            if st == "ok":
                print(f"  dev {idx}: HID++ {r[4]}.{r[5]}  <<< ALIVE")
            elif st:
                print(f"  dev {idx}: {st} {r if isinstance(r,int) else ''}")
        ch.close()

if __name__ == "__main__":
    main()
