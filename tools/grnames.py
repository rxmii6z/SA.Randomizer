"""grnames.py <gta-reversed checkout> <out.tsv> -- the names of gta_sa.exe 1.0 US globals, as gta-reversed declares
them (StaticRef<T>(0xADDR) and *(T*)0xADDR). Writes: address, size (0 = unknown), type, Class::name, comment.
Only facts about the game are taken (an address, its name, its type): no code."""
import os, re, sys
root, out = sys.argv[1], sys.argv[2]
BASIC = {'int8':1,'uint8':1,'char':1,'bool':1,'int16':2,'uint16':2,'int32':4,'uint32':4,'float':4,'int':4,
         'unsigned int':4,'int64':8,'uint64':8,'double':8,'CVector':12,'CVector2D':8,'RwRGBA':4,'CRGBA':4,
         'RwRGBAReal':16,'RwV3d':12,'eWeatherType':2,'eLevelName':4,'size_t':4,'unsigned char':1,'short':2}
def size_of(t):
    t = t.strip()
    if t.endswith('*'): return 4
    m = re.match(r'std::array<(.+),\s*(\d+)>$', t)
    if m:
        s = size_of(m.group(1)); return s * int(m.group(2)) if s else 0
    m = re.match(r'(.+)\[(\d+)\]$', t)
    if m:
        s = size_of(m.group(1)); return s * int(m.group(2)) if s else 0
    return BASIC.get(t, 0)
pat1 = re.compile(r'(\w+)\s*=\s*StaticRef<(.+?)>\(0x([0-9A-Fa-f]{6,7})\)\s*;\s*(//.*)?')
pat2 = re.compile(r'(\w+)\s*=\s*\*\s*\(\s*([\w:<>, ]+?\*?)\s*\*\s*\)\s*0x([0-9A-Fa-f]{6,7})\s*;\s*(//.*)?')
rows = {}
for dp, dn, fn in os.walk(os.path.join(root, 'source')):
    for f in fn:
        if not f.endswith(('.h', '.cpp', '.hpp')): continue
        cls = os.path.splitext(f)[0]
        try: txt = open(os.path.join(dp, f), encoding='utf-8', errors='replace').read()
        except OSError: continue
        for line in txt.split('\n'):
            if line.lstrip().startswith('//'): continue
            for p in (pat1, pat2):
                m = p.search(line)
                if not m: continue
                name, t, a, c = m.group(1), m.group(2), int(m.group(3), 16), (m.group(4) or '').lstrip('/ ').strip()
                if 0x800000 <= a < 0xD00000 and a not in rows:
                    rows[a] = (size_of(t), t.strip(), f"{cls}::{name}", c[:80])
with open(out, 'w', encoding='utf-8') as o:
    for a in sorted(rows):
        s, t, n, c = rows[a]
        o.write(f"{a:08X}\t{s}\t{t}\t{n}\t{c}\n")
print(len(rows), 'names')
