"""Small S01 diagnostic pilot only; never supplies qualification samples."""
import argparse,json,time
from pathlib import Path
from startup_benchmark import LaunchProbe,parse_launch,PKG,ACTIVITY

WARM_FLAGS='0x10008000'  # NEW_TASK | CLEAR_TASK; actual WARM/PID must still be verified

def wait_gone(pid, monotonic=time.monotonic, sleep=time.sleep, limit=3.0):
    begin=monotonic();observed=[]
    while True:
        current=pid();elapsed=monotonic()-begin
        observed.append({'elapsed_ms':round(elapsed*1000),'pid':current})
        if not current:return observed,True
        if elapsed>=limit:return observed,False
        sleep(min(.2,limit-elapsed))

def classify_probe(raw,expected,before_pid,after_pid,foreground):
    r=parse_launch(raw,expected)
    if not after_pid or not foreground:raise ValueError('app not live and foreground after launch')
    if expected in ('WARM','HOT') and before_pid!=after_pid:raise ValueError('process did not remain the same')
    if expected=='COLD' and before_pid:raise ValueError('app had live process before cold launch')
    return r

class Pilot(LaunchProbe):
    def force_stop(self):
        self.adb('shell','am','force-stop',PKG)
        obs,ok=wait_gone(self.pid)
        with (self.out/'force-stop-observations.jsonl').open('a') as f:f.write(json.dumps(obs)+'\n')
        if not ok:raise RuntimeError('force-stop did not produce terminated process in bounded 3s observation')
    def trial(self,mode,i):
        expected='COLD' if mode.endswith('cold') else 'WARM' if mode.endswith('warm') else 'HOT'
        flags=[]
        if mode=='fresh_cold': self.reset_fresh()
        elif mode=='configured_cold':self.force_stop()
        else:
            if not self.foreground():
                self.adb('shell','am','start','-W','-n',ACTIVITY,timeout=45)
                time.sleep(1)
            self.background()
            if expected=='WARM': flags=['-f',WARM_FLAGS]
        prev=self.pid()
        if expected in ('WARM','HOT') and not prev:raise RuntimeError('process lost before launch')
        raw=self.adb('shell','am','start','-W',*flags,'-n',ACTIVITY,timeout=45)
        name=f'{mode}-{i:02}'
        (self.out/(name+'.txt')).write_text(raw)
        after=self.pid()
        fg=self.foreground()
        activity=self.adb('shell','dumpsys','activity','activities')
        (self.out/(name+'-activity.txt')).write_text(activity)
        check=classify_probe(raw,expected,prev,after,fg)
        return dict(check,before_pid=prev,after_pid=after,flags=flags,foreground=fg)
    def run_pilot(self,n):
        self.adb('logcat','-c')
        installed=self.adb('install','-r',str(self.apk),timeout=120)
        (self.out/'install.txt').write_text(installed)
        if 'Success' not in installed:raise RuntimeError('APK installation not confirmed')
        self.adb('shell','svc','wifi','disable');self.adb('shell','svc','data','disable')
        self.adb('shell','settings','put','global','always_finish_activities','0')
        rows=[]
        for mode in ('fresh_cold','configured_cold','configured_warm','configured_hot'):
            if mode=='configured_cold':
                try:self.setup_home()
                except Exception as e:
                    rows.append({'mode':'configured_setup','status':'BLOCKED','reason':repr(e)});break
            for i in range(1,n+1):
                row={'mode':mode,'iteration':i}
                try:row.update(self.trial(mode,i),status='VALID')
                except Exception as e:row.update(status='BLOCKED',reason=repr(e))
                rows.append(row);self.save(rows,n)
                print(json.dumps(row),flush=True)
                # Invalid preflight is a signal; do not repeat the same broken precondition.
                if row['status']=='BLOCKED':break
        return rows
    def save(self,rows,n):
        out={'stage':'S01','diagnostic_only':True,'qualification_credit':False,'api':self.api,
             'expected_pilot_per_mode':n,'samples':rows}
        (self.out/'startup-preflight.json').write_text(json.dumps(out,indent=2)+'\n')
        return out

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--api',type=int,choices=[34,36],required=True)
    p.add_argument('--apk',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--pilot',type=int,default=3,choices=[1,2,3])
    a=p.parse_args();probe=Pilot(a.output,a.apk,a.api,a.pilot)
    rows=[]
    try:rows=probe.run_pilot(a.pilot)
    except Exception as e:rows.append({'mode':'setup','status':'BLOCKED','reason':repr(e)})
    finally:
        if rows:probe.save(rows,a.pilot)
        (probe.out/'device.txt').write_text(probe.adb('shell','getprop',check=False))
        (probe.out/'logcat.txt').write_text(probe.adb('logcat','-d','-t','5000',check=False))
    return 0 if len(rows)==a.pilot*4 and all(r.get('status')=='VALID' for r in rows) else 1
if __name__=='__main__':raise SystemExit(main())
