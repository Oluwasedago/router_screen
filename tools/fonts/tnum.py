import sys
from fontTools.ttLib import TTFont
src, dst = sys.argv[1], sys.argv[2]
f = TTFont(src)
names = set(f.getGlyphOrder())
digits = ["zero","one","two","three","four","five","six","seven","eight","nine"]
cand = [s for s in (".tf", ".tnum") if all(d + s in names for d in digits)]
if not cand:
    print("no tabular glyphs; examples:", [n for n in names if n.startswith("zero")][:10]); sys.exit(1)
suf = cand[0]
for t in f["cmap"].tables:
    if not t.isUnicode(): continue
    for i, d in enumerate(digits):
        cp = 0x30 + i
        if cp in t.cmap: t.cmap[cp] = d + suf
f.save(dst)
print("ok", suf, dst)
