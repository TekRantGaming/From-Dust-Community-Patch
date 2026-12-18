# Button glyphs for the Flash HUD's texture atlas (SandBox_HUD_16x9/16x10/4x3_0_NOMIP: one 1024x1024
# DXT5 level, stored upside down, the same in all three). The HUD shows its "xbox360" or "ps3"
# artwork; both sets are redrawn here: Xbox 360 as Xbox Series, PS3 as PlayStation 5.
# All artwork is drawn by gen_glyphs.py's primitives; nothing of the game's atlas is written out.
#
# The Control settings screen's controller pictures (keyConfigMenu_0_NOMIP) are redrawn too, by
# gen_pads.py.
#
#   python -I gen_hud.py <SandBox_HUD_16x9_0_NOMIP.PC.tdt> <keyConfigMenu_0_NOMIP.PC.tdt> <outdir>
# writes FromDust.CommunityPatch.prompts-hud.bin and previews. The .tdt files are read only to measure the
# glyph rectangles' neighbours and to compute the hashes that recognise the textures in the game.
#
# FromDust.CommunityPatch.prompts-hud.bin, little endian: 'SKH2', u16 atlas count, then for each atlas:
#   u32 FNV-1a of the original level 0, u16 side (DXT5, one level), u16 rect count, rects (u16 x0 y0
#   x1 y1, storage coordinates, exclusive ends), u32 block count, blocks (u16 bx, u16 by, u8 inside,
#   16 bytes DXT5). A block with inside=1 lies within one rect and is copied; the others are merged
#   per pixel.
import os, sys, struct
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import dxt
import gen_glyphs as g
import gen_pads

N = 1024
S = g.S

# Glyphs, upright coordinates (the atlas flipped to its displayed orientation), measured from the
# original: bounding boxes of the visible pixels.
XB = {'a': ('A', '#5dc24a'), 'b': ('B', '#ef4747'), 'x': ('X', '#4a8cf0'), 'y': ('Y', '#f5c623')}
PS = {'cross': '#8fb4ee', 'circle': '#ff7b8a', 'square': '#ea9ed9', 'triangle': '#44d6b9'}
GLYPHS = [
    # Xbox 360 -> Xbox Series
    ('xbox a', (296, 556, 357, 617), lambda w, h: g.face(w, h, 'A', XB['a'][1], 'xbox')),
    ('xbox b', (296, 622, 357, 683), lambda w, h: g.face(w, h, 'B', XB['b'][1], 'xbox')),
    ('xbox x', (296, 688, 357, 749), lambda w, h: g.face(w, h, 'X', XB['x'][1], 'xbox')),
    ('xbox y', (296, 754, 357, 815), lambda w, h: g.face(w, h, 'Y', XB['y'][1], 'xbox')),
    ('xbox lb', (991, 267, 1019, 287), lambda w, h: g.pill(w, h, label='LB', px=h * 0.5)),
    ('xbox rb', (533, 313, 561, 333), lambda w, h: g.pill(w, h, label='RB', px=h * 0.5)),
    ('xbox lt', (873, 312, 901, 334), lambda w, h: g.trigger(w, h, 'LT')),
    ('xbox rt', (907, 312, 935, 334), lambda w, h: g.trigger(w, h, 'RT')),
    ('xbox view', (943, 314, 967, 332), lambda w, h: g.pill(w, h, icon='view')),
    ('xbox menu', (977, 314, 1001, 332), lambda w, h: g.pill(w, h, icon='menu')),
    ('xbox lb large', (776, 264, 838, 291), lambda w, h: g.pill(w, h, label='LB', px=h * 0.52)),
    ('xbox rb large', (842, 264, 904, 291), lambda w, h: g.pill(w, h, label='RB', px=h * 0.52)),
    ('xbox dpad', (294, 950, 360, 1016), lambda w, h: g.dpad(w, h, 'none')),
    # PS3 -> PlayStation 5
    ('ps circle', (393, 309, 423, 339), lambda w, h: g.face(w, h, 'circle', PS['circle'], 'playstation')),
    ('ps cross', (428, 309, 458, 339), lambda w, h: g.face(w, h, 'cross', PS['cross'], 'playstation')),
    ('ps square', (463, 309, 493, 339), lambda w, h: g.face(w, h, 'square', PS['square'], 'playstation')),
    ('ps triangle', (498, 309, 528, 339), lambda w, h: g.face(w, h, 'triangle', PS['triangle'], 'playstation')),
    ('ps l2', (669, 310, 697, 336), lambda w, h: g.trigger(w, h, 'L2')),
    ('ps r2', (703, 310, 731, 336), lambda w, h: g.trigger(w, h, 'R2')),
    ('ps create', (738, 314, 764, 332), lambda w, h: g.pill(w, h, icon='create')),
    ('ps options', (772, 314, 798, 332), lambda w, h: g.pill(w, h, icon='options')),
    ('ps l1', (805, 312, 833, 334), lambda w, h: g.pill(w, h, label='L1', px=h * 0.5)),
    ('ps r1', (839, 312, 867, 334), lambda w, h: g.pill(w, h, label='R1', px=h * 0.5)),
    ('ps dpad', (634, 306, 666, 340), lambda w, h: g.dpad(w, h, 'none')),
]
MARGIN = 2

def tdt_level0(path, side):
    b = open(path, 'rb').read()
    w, h = struct.unpack('<HH', b[0x2a:0x2e])
    assert b[0x24] == 0x0b and (w, h) == (side, side), '%s: not a %dx%d DXT5 texture' % (path, side, side)
    return b[0x2e:0x2e + side * side]

def fnv(data):
    h = 0x811c9dc5
    for c in data:
        h = ((h ^ c) * 0x01000193) & 0xffffffff
    return h

def decode(level0, side):
    import io
    im = Image.open(io.BytesIO(dxt.dds_header(side, side, 1) + level0)).convert('RGBA')
    return np.asarray(im)                  # storage orientation

def section(level0, side, ov, rects):
    """One atlas of the file: ov upright RGBA, rects upright."""
    st = ov[::-1]
    srects = [(x0, side - y1, x1, side - y0) for (x0, y0, x1, y1) in rects]
    blocks = {}
    for x0, y0, x1, y1 in srects:
        for by in range(y0 // 4, (y1 + 3) // 4):
            for bx in range(x0 // 4, (x1 + 3) // 4):
                inside = bx * 4 >= x0 and by * 4 >= y0 and bx * 4 + 4 <= x1 and by * 4 + 4 <= y1
                blocks[(bx, by)] = blocks.get((bx, by), False) or inside
    keys = sorted(blocks, key=lambda k: (k[1], k[0]))
    tiles = np.stack([st[by * 4:by * 4 + 4, bx * 4:bx * 4 + 4] for bx, by in keys])     # n x 4 x 4 x 4
    data = dxt.encode_dxt5(np.ascontiguousarray(tiles.reshape(-1, 4, 4)))              # one 4-row strip
    out = bytearray(struct.pack('<IHH', fnv(level0), side, len(srects)))
    for r in srects:
        out += struct.pack('<4H', *r)
    out += struct.pack('<I', len(keys))
    for i, (bx, by) in enumerate(keys):
        out += struct.pack('<HHB', bx, by, 1 if blocks[(bx, by)] else 0) + data[i * 16:i * 16 + 16]
    print('  side %d: %d rects, %d blocks, hash %08x' % (side, len(srects), len(keys), fnv(level0)))
    return bytes(out)

def preview(orig, ov, rects, crops, path):
    merged = orig.copy()
    for (x0, y0, x1, y1) in rects:
        merged[y0:y1, x0:x1] = ov[y0:y1, x0:x1]
    for name, img in (('original', orig), ('new', merged)):
        side = img.shape[0]
        bg = Image.new('RGBA', (side, side), (40, 44, 48, 255)); bg.alpha_composite(Image.fromarray(np.ascontiguousarray(img)))
        parts = [bg.crop(c) for c in crops]
        sheet = Image.new('RGBA', (sum(p.width for p in parts) + 10 * len(parts), max(p.height for p in parts)), (40, 44, 48, 255))
        x = 0
        for p in parts:
            sheet.paste(p, (x, 0)); x += p.width + 10
        sheet.save(path % name)

def pads(tdt_path, outdir):
    side = 2048
    level0 = tdt_level0(tdt_path, side)
    orig = decode(level0, side)[::-1]
    overlay, rects = gen_pads.draw()
    ov = np.asarray(overlay)
    preview(orig, ov, rects, [(20, 735, 1270, 1080), (1110, 355, 1550, 425)], os.path.join(outdir, 'preview-pads-%s.png'))
    return section(level0, side, ov, rects)

def main(tdt_path, pads_path, outdir):
    from scipy import ndimage
    level0 = tdt_level0(tdt_path, N)
    orig = decode(level0, N)[::-1]         # upright
    lab, n = ndimage.label(orig[..., 3] > 8)
    boxes = [(s[1].start, s[0].start, s[1].stop, s[0].stop) for s in ndimage.find_objects(lab)]
    overlay = Image.new('RGBA', (N, N), (0, 0, 0, 0))
    rects = []
    for name, (x0, y0, x1, y1), draw in GLYPHS:
        # The rect: the glyph plus a margin, kept clear of every other glyph's pixels.
        r = [x0 - MARGIN, y0 - MARGIN, x1 + MARGIN, y1 + MARGIN]
        for bx0, by0, bx1, by1 in boxes:
            if bx0 >= x0 and by0 >= y0 and bx1 <= x1 and by1 <= y1:
                continue                   # part of this glyph
            if bx1 <= r[0] or bx0 >= r[2] or by1 <= r[1] or by0 >= r[3]:
                continue
            # overlaps: pull the nearest side of the rect back to the neighbour
            if bx0 >= x1: r[2] = min(r[2], bx0)
            elif bx1 <= x0: r[0] = max(r[0], bx1)
            elif by0 >= y1: r[3] = min(r[3], by0)
            elif by1 <= y0: r[1] = max(r[1], by1)
        w, h = r[2] - r[0], r[3] - r[1]
        im = draw(w, h).resize((w, h), Image.LANCZOS)
        overlay.alpha_composite(im, (r[0], r[1]))
        rects.append((name, r))
    ov = np.asarray(overlay)
    os.makedirs(outdir, exist_ok=True)
    preview(orig, ov, [r for _, r in rects], [(380, 255, 1024, 345), (285, 545, 370, 1020)], os.path.join(outdir, 'preview-hud-%s.png'))
    print('HUD atlas')
    hud = section(level0, N, ov, [r for _, r in rects])
    print('Control settings atlas')
    pad = pads(pads_path, outdir)
    out = b'SKH2' + struct.pack('<H', 2) + hud + pad
    path = os.path.join(outdir, 'FromDust.CommunityPatch.prompts-hud.bin')
    open(path, 'wb').write(out)
    print(path, len(out), 'bytes')

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else os.path.join(HERE, '..', '..', 'work', 'prompts', 'out'))
