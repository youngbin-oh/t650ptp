"""Dedicated input reader: no UI thread/GIL contention, no HID writes."""
import argparse
from datetime import datetime
import json
from pathlib import Path
import time
import ctypes
import hid

p=argparse.ArgumentParser();p.add_argument('--key',required=True);p.add_argument('--output',required=True)
p.add_argument('--stop',required=True);a=p.parse_args();rows=[];dev=hid.device()
kernel=ctypes.WinDLL('kernel32',use_last_error=True)
kernel.GetSystemTimes.argtypes=[ctypes.POINTER(ctypes.c_uint64)]*3
kernel.GetSystemTimes.restype=ctypes.c_int
last_cpu=None;last_cpu_tick=0

def load_sample():
    global last_cpu,last_cpu_tick
    tick=time.perf_counter()
    if tick-last_cpu_tick<1:return
    idle=ctypes.c_uint64();kern=ctypes.c_uint64();user=ctypes.c_uint64()
    if not kernel.GetSystemTimes(ctypes.byref(idle),ctypes.byref(kern),ctypes.byref(user)):return
    current=(idle.value,kern.value+user.value)
    if last_cpu:
        total=current[1]-last_cpu[1]
        if total>0:mark('system_load',cpu_percent=round(100*(1-(current[0]-last_cpu[0])/total),1))
    last_cpu=current;last_cpu_tick=tick
def mark(event,**kw):
    rows.append(dict(event=event,at=datetime.now().astimezone().isoformat(timespec='milliseconds'),
                     monotonic_ns=time.perf_counter_ns(),**kw))
try:
    targets=[d for d in hid.enumerate(0x046d,0xc52b) if a.key.encode() in d['path'].lower()
             and b'mi_02&col02' in d['path'].lower()]
    if len(targets)!=1:raise RuntimeError('Receiver not uniquely identified')
    dev.open_path(targets[0]['path']);mark('reader_ready',path=targets[0]['path'].decode())
    deadline=time.perf_counter()+90
    while time.perf_counter()<deadline and not Path(a.stop).exists():
        load_sample()
        r=bytes(dev.read(64,25))
        if len(r)<20 or r[:3]!=bytes([0x11,1,15]) or r[3]>>4:continue
        b=r[4:20];contacts=[]
        for off in (2,9):
            f=b[off:off+7]
            contacts.append(dict(fid=f[6]>>4,status=f[2]>>6,type=f[0]>>6,
                                 x=((f[0]&63)<<8)|f[1],y=((f[2]&63)<<8)|f[3],area=f[5]))
        mark('raw',timestamp=(b[0]<<8)|b[1],count=b[15]&15,eof=b[8]&1,
             spurious=(b[8]>>1)&1,button=(b[8]>>2)&1,contacts=contacts,hex=r.hex(' '))
except Exception as exc:mark('error',message=str(exc))
finally:
    dev.close();mark('reader_end')
    Path(a.output).write_text(''.join(json.dumps(x,ensure_ascii=False)+'\n' for x in rows),encoding='utf-8')
