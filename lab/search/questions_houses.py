import osmium,random,re
rng=random.Random(77); H=[];P=[]
for o in osmium.FileProcessor('addr.osm.pbf').with_locations():
    t=o.tags
    if o.is_node(): la,lo=o.location.lat,o.location.lon
    elif o.is_way():
        try: la,lo=o.nodes[0].location.lat,o.nodes[0].location.lon
        except Exception: continue
    else: continue
    if t.get('addr:housenumber') and t.get('addr:street') and re.fullmatch(r'\d+[a-zA-Z]?',t['addr:housenumber']): H.append((t['addr:housenumber'],t['addr:street'],t.get('addr:city',''),la,lo))
    if t.get('amenity')=='fuel' and t.get('access','yes') in('yes','customers','permissive'): P.append((la,lo))
print(len(H),len(P))
out=open('q.tsv','a')
for h,s,c,la,lo in rng.sample(H,1000):
    out.write(f"house\t{h} {s}\t{la+rng.uniform(-.07,.07):.5f}\t{lo+rng.uniform(-.1,.1):.5f}\t{h} {s}\t{la:.6f}\t{lo:.6f}\n")
for la,lo in rng.sample(P,300): out.write(f"nearby\tPetrol station\t{la+rng.uniform(-.004,.004):.5f}\t{lo+rng.uniform(-.006,.006):.5f}\tPetrol station\t{la:.6f}\t{lo:.6f}\n")
# Where am I: on a road that the official list names, as near to its middle as the list says.
n=0
for l in open('q.tsv'):
    f=l.rstrip('\n').split('\t')
    if f[0]=='exact' and n<300: n+=1; out.write(f"reverse\t-\t{f[5]}\t{f[6]}\t{f[4]}\t{f[5]}\t{f[6]}\n")
