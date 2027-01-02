import csv,io,zipfile,random,pyproj,collections
T=pyproj.Transformer.from_crs(27700,4326,always_xy=True)
rng=random.Random(555001)
z=zipfile.ZipFile('on.zip'); roads=[];towns=[]
for n in z.namelist():
    if not (n.startswith('Data/') and n.endswith('.csv')): continue
    for r in csv.reader(io.TextIOWrapper(z.open(n),'utf-8-sig')):
        if r[7]=='Named Road': roads.append(r)
        elif r[6]=='populatedPlace' and r[7] in('City','Town','Village'): towns.append(r)
print(len(roads),'roads',len(towns),'places')
def slip(s):
    spots=[k for k in range(1,len(s)-2) if s[k-1:k+3].isalpha()]
    if not spots: return None
    k=rng.choice(spots); how=rng.randrange(4)
    if how==0: return s[:k]+s[k+1]+s[k]+s[k+2:] if s[k]!=s[k+1] else s[:k]+s[k+1:]
    if how==1: return s[:k]+s[k+1:]
    if how==2: return s[:k]+s[k]+s[k:]
    keys={'a':'sq','b':'vn','c':'xv','d':'sf','e':'wr','f':'dg','g':'fh','h':'gj','i':'uo','j':'hk','k':'jl','l':'k','m':'n','n':'bm','o':'ip','p':'o','q':'w','r':'et','s':'ad','t':'ry','u':'yi','v':'cb','w':'qe','x':'zc','y':'tu','z':'x'}
    return s[:k]+rng.choice(keys.get(s[k].lower(),'e'))+s[k+1:]
out=[]
def add(how,q,near,name,lat,lon): out.append([how,q,f'{near[0]:.5f}',f'{near[1]:.5f}',name,f'{lat:.5f}',f'{lon:.5f}'])
for r in rng.sample(roads,3000):
    lon,lat=T.transform(float(r[8]),float(r[9])); near=(lat+rng.uniform(-.07,.07),lon+rng.uniform(-.1,.1)); n=r[2]
    add('exact',n,near,n,lat,lon)
    s=slip(n)
    if s: add('slip',s,near,n,lat,lon)
    add('start',n[:max(4,len(n)*2//3)],near,n,lat,lon)
    town=r[18].split(' / ')[0]
    if town: add('with-town',f'{n} {town}',(53.48,-2.24),n,lat,lon)
for r in rng.sample(towns,500):
    lon,lat=T.transform(float(r[8]),float(r[9])); near=(lat+rng.uniform(-.4,.4),lon+rng.uniform(-.6,.6))
    add('place',r[2],near,r[2],lat,lon)
cp=[]
z=zipfile.ZipFile('cp.zip')
for n in z.namelist():
    if n.startswith('Data/CSV/') and n.endswith('.csv'):
        cp+=[r for r in csv.reader(io.TextIOWrapper(z.open(n))) if r[1]!='90']
for r in rng.sample(cp,300):
    lon,lat=T.transform(float(r[2]),float(r[3])); p=r[0].replace(' ',''); p=p[:-3]+' '+p[-3:]
    add('postcode',rng.choice([p,p.lower(),p.replace(' ','')]),(52.5,-1.9),p,lat,lon)
csv.writer(open('q2.tsv','w'),delimiter='\t',quoting=csv.QUOTE_NONE,quotechar=None).writerows(out)
print(collections.Counter(x[0] for x in out))
