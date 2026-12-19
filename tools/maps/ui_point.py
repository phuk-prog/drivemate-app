"""Centre of one visible, named Android control from a captured UI hierarchy."""
import re
import sys
import xml.etree.ElementTree as ET

name = sys.argv[2]
matches = [n for n in ET.parse(sys.argv[1]).iter('node')
           if n.get('content-desc') == name or n.get('text') == name]
if not matches:
    raise SystemExit(f'Missing control: {name}')
x1, y1, x2, y2 = map(int, re.findall(r'\d+', matches[0].get('bounds', '')))
if x2 <= x1 or y2 <= y1:
    raise SystemExit(f'Control is offscreen: {name}')
print((x1+x2)//2, (y1+y2)//2)
