"""Copy a font without its OpenType layout tables (GSUB, GPOS, GDEF), which
lv_font_conv cannot read in lucide.ttf. The tables are dropped unread."""
import sys
from fontTools.ttLib import TTFont

f = TTFont(sys.argv[1], lazy=True)
for tag in ("GSUB", "GPOS", "GDEF"):
    if tag in f:
        del f[tag]
f.save(sys.argv[2])
