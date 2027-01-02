"""judge.py ANSWERS.tsv: what was found, and how long it takes on the phone of ../pixel11.json."""
import json,os,sys,re,math,collections,unicodedata
Q=[l.rstrip('\n').split('\t') for l in open('q2.tsv')]
A=collections.defaultdict(list); M={}
for l in open(sys.argv[1]):
    f=l.rstrip('\n').split('\t')
    if f[0]=='Q': M[int(f[1])]=(float(f[2]),float(f[3]),f[4])
    else: A[int(f[1])].append(f[2:])
SLOW=json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','pixel11.json')))['slower_than_this_computer']
def norm(s):
    s=unicodedata.normalize('NFKD',s).encode('ascii','ignore').decode().lower().replace('&','and').replace("'",''); s=re.sub(r'[^a-z0-9]+',' ',s).strip()
    return re.sub(r'\bsaint\b','st',s)
km=lambda a,b,c,d:111.32*math.hypot(a-c,(b-d)*math.cos(math.radians(a)))
top=collections.Counter(); anyw=collections.Counter(); n=collections.Counter(); bad=collections.defaultdict(list); t=collections.defaultdict(list); ag=[]; rt=[]
def p95(v): v=sorted(v); return v[int(.95*(len(v)-1)+.5)]
for i,q in enumerate(Q):
    how=q[0]; n[how]+=1; t[how].append(M[i][0]); 
    if M[i][1]>=0: ag.append(M[i][1])
    lat,lon=float(q[5]),float(q[6])
    if how=='exact' and '|' in M[i][2]:
        d,far=map(float,M[i][2].split('|')); 
        if d>=0: rt.append((d,far))
    if how=='reverse': 
        top[how]+= norm(q[4]) in norm(M[i][2].split('|')[0]) or norm(M[i][2].split('|')[0])==norm(q[4]); 
        if norm(M[i][2].split('|')[0])!=norm(q[4]): bad[how].append((q[4],M[i][2],q[2],q[3]))
        continue
    far={'postcode':.25,'house':.15,'nearby':.1}.get(how,3)
    def ok(a):
        if km(lat,lon,float(a[2]),float(a[3]))>far: return False
        if how in('nearby',): return True
        if how=='house': return norm(a[4]).startswith(norm(q[4]))
        if how=='postcode': return a[1]=='postcode' or norm(q[4]).replace(' ','') in norm(a[4]).replace(' ','')
        x,y=norm(q[4]),norm(a[4]); return x==y or x in y or x.replace(' ','')==y.replace(' ','')
    rank=next((int(a[0]) for a in A[i] if ok(a)),99)
    top[how]+=rank<=3; anyw[how]+=rank<99
    if rank>3: bad[how].append((q[1],q[4],q[5],q[6],rank,[a[4]+', '+a[5] for a in A[i][:3]]))
for h in n: print(f"{h:10} n={n[h]:5} top3={top[h]/n[h]*100:6.2f}% found={anyw[h]/n[h]*100:6.2f}%  ms p50={sorted(t[h])[len(t[h])//2]:.1f} p95={p95(t[h]):.1f} max={max(t[h]):.1f}  phone p95={p95(t[h])*SLOW:.0f}")
print('again p95 phone',round(p95(ag)*SLOW,1),' search+route phone p95',round(p95([a for a,b in rt if b<30000])*SLOW),len(rt))
import json; json.dump(bad,open(sys.argv[1]+'.bad.json','w'))
