"""Fresh S01 lab launch qualifier using strictly classified Android launch observations.
Only disposable synthetic emulator app data is reset. No user data, repo or old tests changed.
am start -W TotalTime is a launch-time proxy, not full usable map/GPS state or field performance.
"""
import argparse,json,math,re,subprocess,time
from pathlib import Path
from emulator_smoke import Smoke, PKG, ACTIVITY

MODES={
 'fresh_cold':('COLD',3000,2000),
 'configured_cold':('COLD',3000,1500),
 'configured_warm':('WARM',1500,800),
 'configured_hot':('HOT',800,400)
}
def parse_launch(raw,expected):
    def field(pattern):
        m=re.search(pattern,raw,re.MULTILINE)
        if not m:raise ValueError('missing launch evidence: '+pattern)
        return m.group(1)
    if field(r'^Status:\s*(\w+)\s*$')!='ok':raise ValueError('launch not successful')
    state=field(r'^LaunchState:\s*(\w+)\s*$')
    if state!=expected:raise ValueError(f'expected {expected}, observed {state}; no substitute')
    if field(r'^Activity:\s*(\S+)\s*$')!=ACTIVITY:raise ValueError('different activity')
    total=int(field(r'^TotalTime:\s*(\d+)\s*$'))
    wait=int(field(r'^WaitTime:\s*(\d+)\s*$'))
    # Zero can be a no-op start, not usable timing evidence.
    if not (0<total<=wait):raise ValueError('invalid/non-observable launch timing')
    return {'launch_state':state,'total_time_ms':total,'wait_time_ms':wait}
def metrics(xs):
    v=sorted(xs);n=len(v)
    return {'n':n,'p50':v[math.ceil(.50*n)-1], 'p95':v[math.ceil(.95*n)-1],'p99':v[math.ceil(.99*n)-1],'max':v[-1],'min':v[0]} if n else {'n':0}

class LaunchProbe(Smoke):
    def __init__(self,out,apk,api,samples):
        super().__init__(out,apk,'startup')
        self.api,self.samples=api,samples
        self.samples_all=[]
    def pid(self):return self.adb('shell','pidof',PKG,check=False).strip()
    def force_stop(self):
        self.adb('shell','am','force-stop',PKG)
        if self.pid():raise RuntimeError('force stop did not terminate app')
    def reset_fresh(self):
        # Test-only, disposable AVD app state. Never use on physical device.
        self.force_stop()
        if 'Success' not in self.adb('shell','pm','clear',PKG):raise RuntimeError('synthetic app reset failed')
    def setup_home(self):
        self.adb('shell','am','start','-W','-n',ACTIVITY,timeout=45)
        time.sleep(2)
        root=self.xml('configured-setup')
        if self.find(root,'Set up DriveMate') is not None:
            node=self.find(root,'Skip setup')
            if node is None:raise RuntimeError('existing setup skip control missing')
            self.tap(node)
        self.grant()
        self.force_stop()
        self.adb('shell','am','start','-W','-n',ACTIVITY,timeout=45)
        time.sleep(2)
        tree=self.xml('configured-home')
        if self.find(tree,'Set up DriveMate') is not None or not self.foreground():raise RuntimeError('configured home precondition unresolved')
    def background(self):
        self.adb('shell','input','keyevent','KEYCODE_HOME')
        time.sleep(1)
        if self.foreground():raise RuntimeError('Home did not background app')
    def prep(self,mode):
        if mode=='fresh_cold':
            self.reset_fresh()
        elif mode=='configured_cold':
            self.force_stop()
        elif mode=='configured_hot':
            if not self.foreground():
                self.adb('shell','am','start','-W','-n',ACTIVITY,timeout=45)
                time.sleep(1)
            prev=self.pid()
            self.background()
            if not prev or self.pid()!=prev:raise RuntimeError('hot process not retained')
        elif mode=='configured_warm':
            if not self.foreground():
                self.adb('shell','am','start','-W','-n',ACTIVITY,timeout=45)
                time.sleep(1)
            prev=self.pid()
            # Android developer "don't keep activities", solely for this AVD:
            # recreate activity while retaining process. Verify launch class.
            self.adb('shell','settings','put','global','always_finish_activities','1')
            try:self.background()
            finally:self.adb('shell','settings','put','global','always_finish_activities','0')
            if not prev or prev!=self.pid():raise RuntimeError('warm process not retained')
    def benchmark(self):
        self.adb('logcat','-c')
        result=self.adb('install','-r',str(self.apk),timeout=120)
        (self.out/'install.txt').write_text(result)
        if 'Success' not in result:raise RuntimeError('APK install not confirmed')
        self.adb('shell','svc','wifi','disable');self.adb('shell','svc','data','disable')
        # Same AVD profile and CPU/cache conditions, distinct first-run state.
        for mode,(launch,limit,stretch) in MODES.items():
            if mode=='configured_cold':
                try:self.setup_home()
                except Exception as e:
                    self.samples_all.append({'mode':mode,'iteration':0,'status':'BLOCKED','reason':repr(e)})
                    break
            for i in range(1,self.samples+1):
                label=f'{mode}-{i:02}'
                record={'mode':mode,'iteration':i,'expected_launch_state':launch,'threshold_ms':limit,'stretch_ms':stretch}
                try:
                    self.prep(mode)
                    raw=self.adb('shell','am','start','-W','-n',ACTIVITY,timeout=45)
                    (self.out/(label+'.txt')).write_text(raw)
                    record.update(parse_launch(raw,launch))
                    if not self.foreground() or not self.pid():raise RuntimeError('app not live and foreground after launch')
                    record['status']='MEASURED'
                except Exception as e:
                    record.update(status='BLOCKED',reason=repr(e))
                self.samples_all.append(record)
                print(json.dumps(record),flush=True)
                # Persist every attempt immediately, including failure.
                self.write_results()
                time.sleep(1)
        return self.write_results()
    def write_results(self):
        summaries={}
        for mode,(launch,limit,stretch) in MODES.items():
            rs=[r for r in self.samples_all if r['mode']==mode]
            xs=[r['total_time_ms'] for r in rs if r['status']=='MEASURED']
            m=metrics(xs);m.update({'required_ms':limit,'stretch_ms':stretch,'expected_n':self.samples,
              'blocked':sum(r['status']!='MEASURED' for r in rs),
              'status':'BLOCKED' if len(xs)!=self.samples else 'PASS' if m['p95']<=limit else 'FAIL'})
            summaries[mode]=m
        final={'stage':'S01','api':self.api,'metric':'Android am start -W TotalTime proxy, not TTFD or map-ready',
               'scope':'offline disposable AVD debug APK, no physical device; whole sample set retained',
               'summary':summaries,'samples':self.samples_all}
        (self.out/'startup-results.json').write_text(json.dumps(final,indent=2)+'\n')
        return final
def main():
    p=argparse.ArgumentParser();p.add_argument('--apk',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--api',type=int,choices=[34,36],required=True);p.add_argument('--samples',type=int,default=20);a=p.parse_args()
    if a.samples<20:raise ValueError('qualified startup cohort requires >=20 per mode')
    obj=LaunchProbe(a.output,a.apk,a.api,a.samples)
    try:obj.benchmark()
    except Exception as e:obj.samples_all.append({'mode':'setup','status':'BLOCKED','reason':repr(e)})
    finally:
        obj.adb('shell','settings','put','global','always_finish_activities','0',check=False)
        obj.adb('logcat','-b','crash','-d',check=False)
        (obj.out/'crash-log.txt').write_text(obj.adb('logcat','-b','crash','-d',check=False))
        (obj.out/'device.txt').write_text(obj.adb('shell','getprop',check=False))
        (obj.out/'logcat.txt').write_text(obj.adb('logcat','-d','-t','5000',check=False))
    r=obj.write_results()
    print(json.dumps(r['summary'],indent=2))
    return 0 if all(x['status']=='PASS' for x in r['summary'].values()) and not any(s.get('status')=='BLOCKED' for s in r['samples']) else 1
if __name__=='__main__':raise SystemExit(main())
