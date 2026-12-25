import osmium,random,re,json,collections
random.seed(33); R={}
def keep(k,x,n=400):   # a fair pick from a stream
    c,l=R.setdefault(k,[0,[]]); R[k][0]+=1; c+=1
    if len(l)<n: l.append(x)
    elif random.random()<n/c: l[random.randrange(n)]=x
PC=re.compile(r'^[A-Z]{1,2}\d[A-Z\d]? \d[A-Z]{2}$')
def kind(t):
    a,s,tr,l=t.get('amenity'),t.get('shop'),t.get('tourism'),t.get('leisure')
    if t.get('railway')=='station' and t.get('station')not in('miniature','subway') and t.get('usage')!='tourism': return 'station'
    if a in('hospital','school','pub','restaurant','cafe','fast_food','fuel','doctors','pharmacy','place_of_worship','bank','library','university','college','theatre','cinema'): return a
    if s=='supermarket' or s in('mall','doityourself','garden_centre','department_store','furniture'): return 'supermarket' if s=='supermarket' else 'big shop'
    if s: return 'small shop'
    if tr in('hotel','guest_house','museum','attraction','camp_site','theme_park','zoo'): return 'hotel' if tr in('hotel','guest_house') else 'visit'
    if l in('sports_centre','park','golf_course','stadium'): return 'leisure'
for o in osmium.FileProcessor('t.osm.pbf',osmium.osm.NODE|osmium.osm.WAY).with_locations():
    t=o.tags
    if not len(t): continue
    if o.is_node(): lat,lon=o.location.lat,o.location.lon
    elif o.is_way():
        try: p=[(n.lat,n.lon) for n in o.nodes]; p=p[:-1] or p; lat=sum(x[0] for x in p)/len(p); lon=sum(x[1] for x in p)/len(p)
        except Exception: continue
    else: continue
    pc=t.get('addr:postcode','').upper(); c=t.get('addr:city') or t.get('addr:town') or t.get('addr:village') or ''; st=t.get('addr:street',''); hn=t.get('addr:housenumber','')
    if PC.match(pc): keep('pc-NI' if pc.startswith('BT') else 'pc-islands' if pc[:2] in('IM','JE','GY') else 'pc-GB',(pc,lat,lon))
    if st and c and re.fullmatch(r'\d+[A-Za-z]?',hn): keep('house',(hn,st,c,pc,lat,lon),1500)
    n=t.get('name'); k=kind(t)
    if n and k and not t.get('disused') : keep('poi:'+k,(n,c,lat,lon),120)
    if n and t.get('place') in('city','town','village','suburb','hamlet'): keep('place:'+t['place'],(n,lat,lon),150)
json.dump({k:v[1] for k,v in R.items()},open('truth.json','w')); print({k:v[0] for k,v in R.items()})
