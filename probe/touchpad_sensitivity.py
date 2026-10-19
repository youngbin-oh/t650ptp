"""Read/change one Windows touchpad setting via the documented 24H2 SPI API."""
import argparse
import ctypes as c
from datetime import datetime
import json
from pathlib import Path

class Parameters(c.Structure):
    # The two BOOL bitfield groups are retained as opaque DWORDs.
    _fields_=[(name,c.c_uint32) for name in (
        'versionNumber','maxSupportedContacts','legacyTouchpadFeatures',
        'statusBits','settingsBits','sensitivityLevel','cursorSpeed',
        'feedbackIntensity','clickForceSensitivity','rightClickZoneWidth','rightClickZoneHeight')]

spi=c.WinDLL('user32',use_last_error=True).SystemParametersInfoW
spi.argtypes=[c.c_uint,c.c_uint,c.c_void_p,c.c_uint];spi.restype=c.c_int

def read():
    p=Parameters();p.versionNumber=1
    if not spi(0xae,c.sizeof(p),c.byref(p),0):raise c.WinError(c.get_last_error())
    return p
def fields(p):return {name:getattr(p,name) for name,_ in p._fields_}

ap=argparse.ArgumentParser();ap.add_argument('--set',type=int,choices=range(5))
ap.add_argument('--evidence');a=ap.parse_args()
before=read();result={'at':datetime.now().astimezone().isoformat(),'before':fields(before)}
if a.set is not None:
    if not a.evidence:raise SystemExit('--evidence is required for changes')
    path=Path(a.evidence)
    if path.exists():raise SystemExit('Refusing to overwrite original settings evidence')
    path.write_text(json.dumps(result,indent=2),encoding='utf-8')
    before.sensitivityLevel=a.set
    if not spi(0xaf,c.sizeof(before),c.byref(before),3):raise c.WinError(c.get_last_error())
    after=read();result['after']=fields(after)
    path.write_text(json.dumps(result,indent=2),encoding='utf-8')
    if after.sensitivityLevel!=a.set:raise SystemExit('Sensitivity read-back mismatch')
    for name in ('settingsBits','cursorSpeed','feedbackIntensity','clickForceSensitivity','rightClickZoneWidth','rightClickZoneHeight'):
        if result['before'][name]!=result['after'][name]:raise SystemExit('Unexpected change: '+name)
print(json.dumps(result,indent=2))
