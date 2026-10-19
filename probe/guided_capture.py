"""Passive, user-started T650 capture with physical-action time markers.
No HID writes or keyboard hooks. Only raw T650 packets are recorded.
"""
import argparse
from datetime import datetime
import json
from pathlib import Path
import threading
import subprocess
import sys
import time
import tkinter as tk
import hid

ap=argparse.ArgumentParser(); ap.add_argument('--output',required=True); ap.add_argument('--title',default='T650 입력 진단')
ap.add_argument('--app-isolation-prefix');ap.add_argument('--profile',choices=['standard','taskview'],default='standard');a=ap.parse_args()
rows=[]; stop=threading.Event(); reader=None; started=None; saved=False
pause_requested=False;pause_deadline=None
stop_path=Path(a.output+'.stop');raw_path=Path(a.output+'.raw')
phases=[
    (5,'준비: T650에서 손을 떼세요.','#f3f4f6','prepare'),
    (20,'패드 중앙에서 한 손가락으로 작은 원을 그리세요.\n가장자리를 피하고 손가락을 떼지 마세요.','#bbf7d0','continuous_one'),
    (5,'지금 손을 떼세요.\n커서가 스스로 움직이는지 보세요.','#fecaca','lift'),
    (10,'한 손가락으로 1초 간격으로\n닿았다 떼기를 반복하세요.','#bfdbfe','separate_touches'),
    (15,'세 손가락 위 스와이프를 5회 해 주세요.\n각 동작 사이에는 손을 완전히 떼세요.','#ddd6fe','three_swipes'),
    (5,'손을 떼고 기다리세요.','#fecaca','final_lift')]
if a.profile=='taskview':
    phases=[
        (3,'준비: T650에서 손을 떼세요.','#f3f4f6','prepare'),
        (10,'T650 중앙에서 한 손가락으로\n작은 원을 계속 그리세요.','#bbf7d0','continuous_one'),
        (20,'원을 계속 그리면서 키보드의 Win+Tab을\n3~4회 눌러 작업 보기를 열고 닫으세요.\n손가락은 계속 대고 움직이세요.','#fde68a','circle_with_taskview'),
        (3,'손을 떼세요.','#fecaca','lift'),
        (10,'세 손가락 위 스와이프를 3회 해 주세요.','#ddd6fe','three_swipes'),
        (3,'손을 떼고 기다리세요.','#fecaca','final_lift')]

def mark(event,**kw):
    rows.append(dict(event=event,at=datetime.now().astimezone().isoformat(timespec='milliseconds'),
                     monotonic_ns=time.perf_counter_ns(),**kw))

def finish(aborted=False):
    global saved
    if saved: return
    if a.app_isolation_prefix:Path(a.app_isolation_prefix+'.restore-request').touch()
    stop_path.touch()
    if reader:
        try: reader.wait(timeout=5)
        except subprocess.TimeoutExpired: mark('error',message='Reader did not finish within 5s')
    if raw_path.exists():
        rows.extend(json.loads(x) for x in raw_path.read_text(encoding='utf-8').splitlines())
        rows.sort(key=lambda x:x['monotonic_ns'])
    mark('end',aborted=aborted)
    path=Path(a.output);path.parent.mkdir(parents=True,exist_ok=True)
    path.write_text(''.join(json.dumps(r,ensure_ascii=False)+'\n' for r in rows),encoding='utf-8')
    saved=True
    label.config(text='시험 완료\n\nCodex에 끊김 / 손 뗀 뒤 이동 /\n잘못된 제스처 여부를 알려 주세요.',bg='#f3f4f6')
    timer.config(text='기록 저장 완료')
    button.config(text='닫기',state='normal',command=root.destroy)

def tick(index,deadline):
    left=max(0,deadline-time.perf_counter())
    timer.config(text=f'{left:.0f}초')
    if left<=0:
        index+=1
        if index==len(phases): finish(); return
        duration,text,bg,name=phases[index]
        mark('phase',name=name,duration=duration)
        label.config(text=text,bg=bg);root.bell()
        deadline=time.perf_counter()+duration
    root.after(100,lambda:tick(index,deadline))

def start():
    global reader,started,pause_requested,pause_deadline
    try:
        if a.app_isolation_prefix:
            prefix=a.app_isolation_prefix
            if not pause_requested:
                Path(prefix+'.pause-request').touch();pause_requested=True
                pause_deadline=time.perf_counter()+45;button.config(state='disabled')
            if Path(prefix+'.pause-error').exists():
                raise RuntimeError(Path(prefix+'.pause-error').read_text(encoding='utf-8-sig'))
            if not Path(prefix+'.pause-ready').exists():
                if time.perf_counter()>pause_deadline:raise RuntimeError('상주 프로그램 비교 준비 시간 초과')
                label.config(text='비교 시험 준비 중입니다.\n단축키, 제스처, 사전 프로그램을 잠시 종료합니다.')
                root.after(200,start);return
            mark('input_apps_paused',details=json.loads(Path(prefix+'.pause-ready').read_text(encoding='utf-8-sig')))
        vendor=[d for d in hid.enumerate(0x1209,0xC650) if d['usage_page']==0xff42]
        if len(vendor)!=1: raise RuntimeError('T650 가상 장치를 하나만 찾을 수 없습니다.')
        v=hid.device();v.open_path(vendor[0]['path'])
        try: status=bytes(v.get_feature_report(9,64))
        finally:v.close()
        key=status[16:48].decode('utf-16-le').split('\0')[0].lower()
        if not key: raise RuntimeError('T650을 한번 터치해 깨운 뒤 다시 시작하세요.')
        targets=[d for d in hid.enumerate(0x046d,0xc52b)
                 if key.encode() in d['path'].lower() and b'mi_02&col02' in d['path'].lower()]
        if len(targets)!=1: raise RuntimeError('현재 T650 수신기를 식별할 수 없습니다.')
        mark('start',receiver_key=key,passive=True)
        reader=subprocess.Popen([sys.executable,str(Path(__file__).with_name('passive_capture.py')),'--key',key,'--output',str(raw_path),'--stop',str(stop_path)],creationflags=subprocess.CREATE_NO_WINDOW)
        button.config(state='disabled');started=time.perf_counter()
        duration,text,bg,name=phases[0];mark('phase',name=name,duration=duration)
        label.config(text=text,bg=bg);tick(0,started+duration)
    except Exception as exc:
        if a.app_isolation_prefix:Path(a.app_isolation_prefix+'.restore-request').touch()
        label.config(text=str(exc))

root=tk.Tk();root.title(a.title);root.geometry('640x330');root.attributes('-topmost',True)
label=tk.Label(root,text='약 1분 동안 화면의 안내에 따라 주세요.\n\n준비되면 시작을 누르세요.\n화면의 단계에 맞춰 접촉 원본을 기록합니다.',font=('Malgun Gothic',15),wraplength=610,bg='#f3f4f6')
label.pack(fill='both',expand=True,padx=8,pady=8)
timer=tk.Label(root,text='손가락 시험을 시작할 때만 기록합니다.',font=('Malgun Gothic',13));timer.pack()
button=tk.Button(root,text='시작',font=('Malgun Gothic',14),command=start);button.pack(pady=12)
def close():
    if a.app_isolation_prefix:Path(a.app_isolation_prefix+'.restore-request').touch()
    if started and not saved:finish(True)
    root.destroy()
root.protocol('WM_DELETE_WINDOW',close);root.mainloop()
