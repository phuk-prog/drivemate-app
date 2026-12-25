# cut_map.sh ROADS.osm.pbf OUT.osm.pbf NODES...: the roads that touch these routes, with their points and turn rules
set -e
R=$1; o=$2; shift 2; T=$(mktemp -d)
cut -f7 "$@" | tr ',' '\n' | sort -un | sed 's/^/n/' > $T/n.txt
nice osmium getparents -f pbf -O $R -i $T/n.txt -o $T/a.pbf
osmium cat $T/a.pbf -t way -f opl | cut -d' ' -f1 > $T/w.txt
nice osmium getparents -f pbf -O $R -i $T/w.txt -o $T/b.pbf
osmium cat $T/a.pbf $T/b.pbf -t relation -f opl | cut -d' ' -f1 >> $T/w.txt || true
sort -u $T/w.txt > $T/ids.txt; wc -l $T/n.txt $T/ids.txt
nice osmium getid -r -f pbf -O $R -i $T/ids.txt -o $o
rm -r $T; ls -la $o
