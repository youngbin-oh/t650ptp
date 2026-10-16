"""Static validation of G_PtpReportDescriptor in driver/descriptor.h.

Parses HID short items, tracks collections, and computes per-report-id
payload sizes for INPUT/OUTPUT/FEATURE. Exits nonzero on any structural
error. No hardware needed.
"""
import re, sys

SRC = "../driver/descriptor.h"

ITEM_PREFIX = {0: ("Main", 0), 1: ("Global", 0), 2: ("Local", 0), 3: ("Reserved", 0)}
MAIN_NAMES = {8: "INPUT", 9: "OUTPUT", 11: "FEATURE", 0xA >> 4: None}
GLOBAL_NAMES = {0x84: "USAGE_PAGE", 0x94: "LOGICAL_MINIMUM", 0xA4: "LOGICAL_MAXIMUM",
                0xB4: "PHYSICAL_MINIMUM", 0xC4: "PHYSICAL_MAXIMUM",
                0x54: "UNIT_EXPONENT", 0x64: "UNIT",
                0x74: "REPORT_SIZE", 0x94: "REPORT_COUNT", 0x85: "REPORT_ID"}

MAIN = {0x80: "INPUT", 0x90: "OUTPUT", 0xB0: "FEATURE", 0xA0: "COLLECTION",
        0xC0: "END_COLLECTION"}


def load_bytes():
    txt = open(SRC, encoding="utf-8").read()
    m = re.search(r"G_PtpReportDescriptor\[\] = \{(.*?)\};", txt, re.S)
    body = m.group(1)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    body = re.sub(r"//.*", "", body)
    toks = re.findall(r"0x[0-9A-Fa-f]+|\b[A-Z_][A-Z_0-9]+\b", body)
    out = []
    for t in toks:
        if t.startswith("0x"):
            out.append(int(t, 16))
        elif t.startswith("RID_") or t == "FINGER_COLLECTION":
            # expand macros
            if t == "FINGER_COLLECTION":
                out += FINGER_BYTES
            else:
                out.append(RIDS[t])
    return out


RIDS = {"RID_TOUCH_INPUT": 5, "RID_INPUTMODE": 4, "RID_SWITCHES": 6,
        "RID_MAXCOUNT": 7, "RID_PTPHQA": 8, "RID_VENDOR": 9}

# expand FINGER_COLLECTION macro from header: lines between the
# "#define FINGER_COLLECTION" line and the first bare "0xC0" item
_fsrc = open(SRC, encoding="utf-8").read()
_fc_sec = _fsrc.split("#define FINGER_COLLECTION", 1)[1].split(
    "static const UCHAR", 1)[0]
_fc_sec = re.sub(r"/\*.*?\*/", "", _fc_sec, flags=re.S)
_fc_sec = _fc_sec.replace("\\", " ")
FINGER_BYTES = [int(t, 16) for t in re.findall(r"0x[0-9A-Fa-f]+", _fc_sec)]


def parse(data):
    i = 0
    gstack = []
    glob = {"USAGE_PAGE": 0, "LOGICAL_MINIMUM": 0, "LOGICAL_MAXIMUM": 0,
            "REPORT_SIZE": 8, "REPORT_COUNT": 0, "REPORT_ID": 0}
    usages = []
    depth = 0
    report_sizes = {}   # rid -> {"INPUT":bits,"OUTPUT":bits,"FEATURE":bits}
    usage_stack = []
    errors = []

    while i < len(data):
        b = data[i]; i += 1
        if b == 0xFE:  # long item
            size = data[i]; i += 1 + size
            continue
        typ = (b >> 2) & 3
        tag = b >> 4
        size = b & 3
        if size == 3:
            size = 4
        val = 0
        for j in range(size):
            val |= data[i] << (8 * j)
            i += 1
        sval = val
        if size and val & (1 << (size * 8 - 1)):
            sval = val - (1 << (size * 8))

        if typ == 1:  # global
            gname = {0: "USAGE_PAGE", 1: "LOGICAL_MINIMUM", 2: "LOGICAL_MAXIMUM",
                     3: "PHYSICAL_MINIMUM", 4: "PHYSICAL_MAXIMUM",
                     5: "UNIT_EXPONENT", 6: "UNIT", 7: "REPORT_SIZE",
                     8: "REPORT_ID", 9: "REPORT_COUNT",
                     10: "PUSH", 11: "POP"}.get(tag)
            if gname == "PUSH":
                gstack.append(dict(glob))
            elif gname == "POP":
                glob = gstack.pop()
            elif gname:
                glob[gname] = sval if gname.endswith("MINIMUM") else val
        elif typ == 2:  # local
            if tag == 0:
                usage_stack.append(val)   # USAGE
            elif tag == 1:
                usage_stack.append(("min", val))
            elif tag == 2:
                usage_stack.append(("max", val))
        elif typ == 0:  # main
            if tag == 0xA:
                depth += 1
                usage_stack.clear()
            elif tag == 0xC:
                depth -= 1
                if depth < 0:
                    errors.append("unbalanced END_COLLECTION")
            elif tag in (8, 9, 11):
                kind = {8: "INPUT", 9: "OUTPUT", 11: "FEATURE"}[tag]
                rid = glob["REPORT_ID"]
                bits = glob["REPORT_SIZE"] * glob["REPORT_COUNT"]
                if bits:
                    r = report_sizes.setdefault(
                        rid, {"INPUT": 0, "OUTPUT": 0, "FEATURE": 0})
                    r[kind] += bits
                usage_stack.clear()
        if i > len(data):
            errors.append("item overruns descriptor")
            break
    return report_sizes, depth, errors


def main():
    data = load_bytes()
    print(f"descriptor: {len(data)} bytes")
    sizes, depth, errors = parse(data)
    if depth != 0:
        errors.append(f"collections unbalanced, depth={depth}")
    for rid, m in sorted(sizes.items()):
        for k, bits in m.items():
            if bits % 8:
                errors.append(f"rid {rid} {k} not byte-aligned ({bits} bits)")
            print(f"  rid {rid} {k}: {bits} bits = {bits // 8}B (+id)")

    # expectations (current descriptor: rid5 input 5x9B+scantime+count+btn,
    # rid4/6/7/8 features, rid9 vendor output+feature)
    exp = {(5, "INPUT"): 49, (7, "FEATURE"): 2, (8, "FEATURE"): 256,
           (4, "FEATURE"): 1, (6, "FEATURE"): 1,
           (9, "OUTPUT"): 63, (9, "FEATURE"): 63}
    for (rid, k), want in exp.items():
        got = sizes.get(rid, {}).get(k, 0) // 8
        status = "OK" if got == want else "MISMATCH"
        print(f"  check rid{rid} {k}: want {want}B got {got}B -> {status}")
        if got != want:
            errors.append(f"rid{rid} {k} size {got} != {want}")

    for e in errors:
        print("ERROR:", e)
    sys.exit(1 if errors else 0)


if __name__ == "__main__":
    main()
