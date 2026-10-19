"""Summarize marked, passive captures without assuming every gap is a fault."""
import argparse
from collections import Counter
import json
from pathlib import Path

p=argparse.ArgumentParser();p.add_argument('capture');a=p.parse_args()
rows=[json.loads(s) for s in Path(a.capture).read_text(encoding='utf-8-sig').splitlines()]
phases=[r for r in rows if r['event']=='phase']
end=max(r['monotonic_ns'] for r in rows)
result=[]
for i,phase in enumerate(phases):
    stop=phases[i+1]['monotonic_ns'] if i+1<len(phases) else end
    # Allow reaction time at the beginning/end of continuous contact.
    margin=700_000_000 if phase['name']=='continuous_one' else 0
    selected=[r for r in rows if phase['monotonic_ns']+margin<=r['monotonic_ns']<stop-margin]
    raw=[r for r in selected if r['event']=='raw']
    gaps=[(b['monotonic_ns']-x['monotonic_ns'])/1e6 for x,b in zip(raw,raw[1:])]
    loads=[r['cpu_percent'] for r in selected if r['event']=='system_load']
    result.append(dict(phase=phase['name'],start=phase['at'],packets=len(raw),
                       counts=dict(sorted(Counter(r['count'] for r in raw).items())),
                       max_gap_ms=round(max(gaps,default=0),1),
                       gaps_over_60ms=sum(x>60 for x in gaps),
                       zero_times=[r['at'] for r in raw if r['count']==0],
                       cpu_mean=round(sum(loads)/len(loads),1) if loads else None,
                       cpu_max=max(loads,default=None)))
print(json.dumps(result,ensure_ascii=False,indent=2))
