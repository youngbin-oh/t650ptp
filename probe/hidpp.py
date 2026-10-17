"""Minimal HID++ (Unifying/DJ) client.

This receiver (C52B) splits the transport by report size across collections:
  usage ff00/0001 -> 7B  reports (0x10 short,  RAP)
  usage ff00/0002 -> 20B reports (0x11 long,   FAP)
  usage ff00/0004 -> 32B reports (0x12 vlong)

Wire format:
  [rid, dev_idx, sub_or_feat, reg_or_funcswid, params...]
  dev_idx: 0xFF = receiver, 1..6 = paired devices.
  funcswid = (function_id << 4) | software_id; we use swid=0x1.
  Errors: 0x8F (RAP) / 0xFF (FAP2.0).
"""

import time
import hid

RID_SHORT = 0x10
RID_LONG = 0x11
SW_ID = 0x01


def find_dj_paths(vid=0x046D, pid=0xC52B):
    """Return (short_path, long_path) for each receiver present."""
    out = []
    grouped = {}
    for d in hid.enumerate(vid, pid):
        if d["usage_page"] != 0xFF00:
            continue
        # group by receiver instance: the segment after '#' minus the
        # per-collection &NNNN tail (the part before &ColNN is identical
        # for every receiver - using it would merge all receivers)
        p = d["path"].decode()
        seg = p.split("#")
        base = seg[2].rsplit("&", 1)[0] if len(seg) > 2 else p
        grouped.setdefault(base, {})[d["usage"]] = d["path"]
    for base, m in grouped.items():
        short = m.get(0x0001)
        lng = m.get(0x0002)
        vlong = m.get(0x0004) or m.get(0x0003)
        if short and lng:
            out.append((short, lng, vlong))
    return out


class Hidpp:
    """Speaks HID++ over one receiver's short+long collections."""

    def __init__(self, short_path, long_path, vlong_path=None):
        self.shorts = hid.device(); self.shorts.open_path(short_path)
        self.longs = hid.device(); self.longs.open_path(long_path)
        self.vlong = None
        if vlong_path:
            try:
                self.vlong = hid.device(); self.vlong.open_path(vlong_path)
            except Exception:
                self.vlong = None
        self._lock = __import__("threading").Lock()
        self.listeners = []          # async report callbacks
        self._pending = {}           # match-key -> queue.Queue
        import queue, threading
        self._q = queue
        self._run = True
        self._threads = [
            threading.Thread(target=self._reader, args=(self.shorts,), daemon=True),
            threading.Thread(target=self._reader, args=(self.longs,), daemon=True),
        ]
        for t in self._threads:
            t.start()

    def close(self):
        self._run = False
        for d in (self.shorts, self.longs, self.vlong):
            if d:
                try: d.close()
                except Exception: pass

    def _reader(self, dev):
        while self._run:
            try:
                r = dev.read(64, timeout_ms=300)
            except Exception:
                break
            if not r:
                continue
            r = bytes(r)
            key = (r[1] if len(r) > 3 else 0, r[2], r[3])
            q = self._pending.get(key)
            if q is not None:
                q.put(r)
                continue
            # error replies
            if len(r) > 5 and r[2] == 0x8F:
                ekey = (r[1], r[3], r[4])
                q = self._pending.get(ekey)
                if q is not None:
                    q.put(("rap_err", r[5])); continue
            if len(r) > 5 and r[2] == 0xFF:
                ekey = (r[1], r[3], r[4])
                q = self._pending.get(ekey)
                if q is not None:
                    q.put(("fap_err", r[5])); continue
            for cb in self.listeners:
                cb(r)

    def _send(self, buf):
        rid = buf[0]
        dev = {RID_SHORT: self.shorts, RID_LONG: self.longs}.get(rid, self.vlong)
        if dev is None:
            dev = self.longs
        return dev.write(bytes(buf)) == len(buf)

    def transact(self, buf, timeout_ms=1000, retries=1):
        """Send, wait for matching reply. Returns report bytes or error tuple."""
        key = (buf[1], buf[2], buf[3])
        q = self._q.Queue()
        with self._lock:
            self._pending[key] = q
        try:
            for _ in range(retries):
                if not self._send(buf):
                    return ("write_fail", None)
                try:
                    r = q.get(timeout=timeout_ms / 1000.0)
                    return ("ok", r) if isinstance(r, (bytes, bytearray)) else r
                except self._q.Empty:
                    continue
            return ("timeout", None)
        finally:
            with self._lock:
                self._pending.pop(key, None)

    def rap(self, dev_idx, sub_id, reg, params=(), **kw):
        buf = bytes([RID_SHORT, dev_idx, sub_id, reg, *list(params)[:3]]).ljust(7, b"\0")
        return self.transact(buf, **kw)

    def fap(self, dev_idx, feat_idx, func, params=(), **kw):
        # rotate the software-id nibble so late replies from an older
        # request can never satisfy the pending matcher
        sw = getattr(self, "_sw", 0)
        self._sw = (sw + 1) & 0xF or 1
        buf = bytes([RID_LONG, dev_idx, feat_idx, (func << 4) | sw,
                     *params]).ljust(20, b"\0")
        return self.transact(buf, **kw)

    def ping(self, dev_idx, **kw):
        st, r = self.rap(dev_idx, 0x00, 0x10 | SW_ID, [0, 0, 0x5A], **kw)
        if st == "ok":
            return (r[4], r[5])
        return None


def get_feature(pp, dev_idx, feature):
    """Root::getFeatureId. Returns feature index or 0."""
    st, r = pp.fap(dev_idx, 0x00, 0x00, [feature >> 8, feature & 0xFF])
    if st == "ok":
        return r[4]
    return 0


def get_device_name(pp, dev_idx, idx_name):
    st, r = pp.fap(dev_idx, idx_name, 0x00)
    if st != "ok":
        return None
    n = r[4]
    name = b""
    for base in range(0, n, 16):
        st, r = pp.fap(dev_idx, idx_name, 0x01, [base])
        if st == "ok":
            name += bytes(r[4:20])
    return name.split(b"\0")[0].decode("ascii", "replace")


RAP_ERRORS = {
    0x01: "invalid_subid", 0x02: "invalid_addr", 0x03: "invalid_value",
    0x04: "connect_fail", 0x05: "too_many_dev", 0x08: "unknown_device",
    0x09: "resource_err", 0x0A: "req_unavail",
}
FAP_ERRORS = {0x06: "bad_feat_idx", 0x07: "bad_func", 0x09: "unsupported"}
