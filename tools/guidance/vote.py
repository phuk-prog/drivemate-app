"""vote.py DUMP.jsonl BASE [KIND N]: DriveMate against the other engines, junction by junction, by majority.

BASE.V, BASE.O and BASE.G are from ask_engines.py. KIND (exit, side, lanes, missed, alone) lists N examples.
"""
import sys,json,math,collections,os,random
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import audit
Js=[audit.Journey(x) for x in open(sys.argv[1])]
E=[e for e in 'VOG' if os.path.exists(sys.argv[2]+'.'+e)]
R=collections.defaultdict(list); ok=set()
for e in E:
    for l in open(sys.argv[2]+'.'+e):
        j,_,k,la,lo,x=l.rstrip('\n').split('\t')
        if k=='OK': ok.add((j,e))
        else: R[j,e,k].append((float(la),float(lo),x))
c=collections.Counter(); ex=collections.defaultdict(list); per=collections.Counter()
K=audit.KINDS
def near(j,e,k,p,w):
    b=min(R[j.id,e,k],key=lambda r:audit.metres(p,r),default=None)
    return b[2] if b and audit.metres(p,b)<=w else None
def side(x): return None if x is None else -1 if 'left' in x else 1 if 'right' in x else 0
for j in Js:
    es=[e for e in E if (j.id,e) in ok]
    if len(es)<2: c['journeys left out']+=1; continue
    c['journeys']+=1; c['mi']+=j.at[-1]/1609.344
    for s in j.steps[1:-1]:
        k=K[s['type']]; p=j.points[s['point']]; w=f"{j.id} {p[0]:.5f},{p[1]:.5f} {s['text']}"
        if k=='roundabout':
            v={e:near(j,e,'R',p,30) for e in es}; v={e:int(float(x)) for e,x in v.items() if x and float(x)>0}
            for e,x in v.items(): per[e,'exit',x==s['exit']]+=1
            if len(v)>=2:
                m,n=collections.Counter(v.values()).most_common(1)[0]
                if n>=2:
                    c['exit votes']+=1; c['exit agree']+=m==s['exit']
                    if m!=s['exit']: ex['exit'].append(w+f" ours {s['exit']} votes {v} turn {s['turn']:.0f}")
                else: c['exit split']+=1
        elif k in('left','right','sharp_left','sharp_right','slight_left','slight_right'):
            v={e:near(j,e,'T',p,25) for e in es}; sg=-1 if 'left' in k else 1
            n=sum(x is not None for x in v.values())
            for e,x in v.items():
                if x is not None: per[e,'side',side(x)==sg]+=1
            if n>=2:
                c['side votes']+=1; good=sum(side(x)==sg for x in v.values() if x is not None)
                c['side agree']+=good*2>=n
                if good*2<n: ex['side'].append(w+f" votes {v} road {j.bend(s['at'],s['leave']):.0f}")
            c['turns']+=1
            if n==0: c['turn, nobody else']+=1; ex['alone'].append(w+f" road {j.bend(s['at'],s['leave']):.0f}")
        if s['lanes']:
            u=''.join('1' if x.endswith('*') else '0' for x in s['lanes']); v={e:near(j,e,'L',p,14) for e in es}; v={e:x for e,x in v.items() if x and len(x)==len(u)}
            for e,x in v.items(): per[e,'lanes',x==u]+=1
            if len(v)==2 and len(set(v.values()))==1:
                c['lane votes']+=1; c['lane agree']+=u in v.values()
                if u not in v.values(): ex['lanes'].append(w+f" {s['lanes']} votes {v}")
    for s in j.passes:
        u=''.join('1' if x.endswith('*') else '0' for x in s['lanes']); p=j.points[s['point']]; v={e:near(j,e,'L',p,14) for e in es}; v={e:x for e,x in v.items() if x and len(x)==len(u)}
        if len(v)==2 and len(set(v.values()))==1:
            c['lane votes']+=1; c['lane agree']+=u in v.values()
            if u not in v.values(): ex['lanes'].append(f"{j.id} {p[0]:.5f},{p[1]:.5f} straight on {s['lanes']} votes {v}")
    # turns the others announce and we do not
    pts=[((x[0],x[1]),e,x[2]) for e in es for x in R[j.id,e,'T'] if x[2] in('left','right')]
    done=[]
    for p,e,x in pts:
        if any(audit.metres(p,q)<30 for q in done): continue
        done.append(p); who={f for q,f,y in pts if audit.metres(p,q)<25 and side(y)==side(x)}
        if len(who)<2: continue
        c['turns by 2 or more']+=1
        i=min(range(len(j.points)),key=lambda i:audit.metres(p,j.points[i])); a=j.at[i]
        if audit.metres(p,j.points[i])>25 or a<30 or a>j.at[-1]-30: continue
        if not any(s['at']-45<=a<=max(s['at'],s['leave'])+45 for s in j.steps):
            c['missed']+=1; ex['missed'].append(f"{j.id} {p[0]:.5f},{p[1]:.5f} {x} by {sorted(who)} road {j.bend(a):.0f} on {j.road(i)[1:4]}")
print(E,dict(c)); 
P=lambda a,b:f"{100*c[a]/max(1,c[b]):.1f}% of {c[b]}"
print("exit numbers as the majority:",P('exit agree','exit votes'),"| side:",P('side agree','side votes'),"| lanes:",P('lane agree','lane votes'),"| turns by two or more we miss:",c['missed'],"of",c['turns by 2 or more'],"| turns nobody else gives:",P('turn, nobody else','turns'))
for e in E: print(e,{k:f"{100*per[e,k,True]/max(1,per[e,k,True]+per[e,k,False]):.1f}% of {per[e,k,True]+per[e,k,False]}" for k in('exit','side','lanes')})
if len(sys.argv)>3:
    x=ex[sys.argv[3]]; random.seed(1); random.shuffle(x); [print("  ",y[:260]) for y in x[:int(sys.argv[4])]]
