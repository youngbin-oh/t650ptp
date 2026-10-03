import hidpp

def main():
    chans = hidpp.find_dj_channels()
    for ch in chans:
        tag = ch.path.decode().split('#')[1]
        if 'Col01' not in tag:
            continue
        print(f"=== {tag}")
        # connection state register 0x02 (short read)
        st, r = ch.rap(0xFF, 0x81, 0x02)
        print(f"  conn-state reg0x02: {st} {r.hex() if hasattr(r,'hex') else r}")
        # pairing info long register 0xB5, sub-indexes
        for i in range(6):
            for sub in (0x00 + i, 0x20 + i, 0x30 + i, 0x40 + i):
                st, r = ch.rap(0xFF, 0x83, 0xB5, [sub])
                if st == "ok":
                    print(f"  B5[{sub:02x}]: {bytes(r[4:]).hex()}  ascii={bytes(r[4:])!r}")
                else:
                    print(f"  B5[{sub:02x}]: {st} {r if isinstance(r,int) else ''}")
        ch.close()

if __name__ == "__main__":
    main()
