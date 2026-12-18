# Bakes the Linux installer's text: Noto Sans SemiCondensed (SIL Open Font License 1.1) in three
# weights, each at a ladder of pixel sizes, as alpha bitmaps with their metrics. The installer draws
# text from these with no font library, so the AppImage needs none from the system.
#
#   python bake_font.py <fonts dir> <out .bin>
#
# Layout (little endian):
#   "FDF1" u32 weights u32 sizes u32 chars, u16 size[sizes], u32 codepoint[chars]
#   per weight, per size: i16 ascent, i16 descent, then per char: u16 w, u16 h, i16 left, i16 top,
#                         u16 advance (1/64 px), u32 offset of the bitmap from the file's start
#   bitmaps (w*h bytes of coverage each)
import os, struct, sys
from PIL import Image, ImageDraw, ImageFont

WEIGHTS = ['NotoSans-SemiCondensedLight.ttf', 'NotoSans-SemiCondensed.ttf', 'NotoSans-SemiCondensedSemiBold.ttf']
SIZES = [12, 14, 16, 18, 21, 24, 27, 31, 35, 40, 46, 53, 61, 70, 80, 92, 106, 122]
CHARS = list(range(32, 127)) + [0xA9, 0xB7, 0x2013, 0x2014, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x203A, 0x2192]

def main(src, out):
    head = b'FDF1' + struct.pack('<III', len(WEIGHTS), len(SIZES), len(CHARS))
    head += struct.pack('<%dH' % len(SIZES), *SIZES) + struct.pack('<%dI' % len(CHARS), *CHARS)
    table_size = len(WEIGHTS) * len(SIZES) * (4 + len(CHARS) * 14)
    tables, bitmaps = [], bytearray()
    base = len(head) + table_size
    for wname in WEIGHTS:
        path = os.path.join(src, wname)
        for size in SIZES:
            f = ImageFont.truetype(path, size)
            asc, desc = f.getmetrics()
            t = struct.pack('<hh', asc, desc)
            for cp in CHARS:
                ch = chr(cp)
                x0, y0, x1, y1 = f.getbbox(ch, anchor='ls')
                w, h = max(0, x1 - x0), max(0, y1 - y0)
                adv = int(round(f.getlength(ch) * 64))
                off = base + len(bitmaps)
                if w and h:
                    im = Image.new('L', (w, h), 0)
                    ImageDraw.Draw(im).text((-x0, -y0), ch, font=f, fill=255, anchor='ls')
                    bitmaps += im.tobytes()
                t += struct.pack('<HHhhHI', w, h, x0, -y0, adv, off)
            tables.append(t)
    data = head + b''.join(tables) + bytes(bitmaps)
    assert len(head) + sum(map(len, tables)) == base
    open(out, 'wb').write(data)
    print('wrote %s: %d bytes' % (out, len(data)))

main(sys.argv[1], sys.argv[2])
