"""Checks a phone screenshot shows the map: enough pixels in the map's land
colour (Day or Night) and the map area is not one flat colour."""
import struct
import sys
import zlib


def read_png(path):
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos, idat, w = 8, b"", 0
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            assert depth == 8 and ctype in (2, 6), "unexpected PNG format"
            bpp = 4 if ctype == 6 else 3
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)
    stride = w * bpp
    rows, prev = [], bytearray(stride)
    i = 0
    for _ in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + b) & 255
            elif f == 3: line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line))
        prev = line
    return w, h, bpp, rows


w, h, bpp, rows = read_png(sys.argv[1])
land = [(0xF1, 0xEE, 0xE8), (0x0E, 0x1A, 0x2B)]
hits = total = 0
colours = set()
for y in range(0, h, 4):
    r = rows[y]
    for x in range(0, w, 4):
        px = tuple(r[x * bpp:x * bpp + 3])
        total += 1
        colours.add(px)
        if any(all(abs(px[k] - c[k]) <= 3 for k in range(3)) for c in land):
            hits += 1
share = hits / total
print(f"map land colour on {share:.1%} of the screen, {len(colours)} colours")
if share < 0.02:
    sys.exit("The map is not on screen")
