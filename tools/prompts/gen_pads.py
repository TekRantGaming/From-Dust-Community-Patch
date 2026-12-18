# Controller pictures of the Control settings screen (keyConfigMenu_0_NOMIP, 2048x2048 DXT5, stored
# upside down). The game shows an Xbox 360 pad, a PlayStation 3 pad, their trigger and bumper pieces
# and the "RT + LT" / "R2 + L2" icons; this draws an Xbox Series pad and a DualSense pad in their
# place, in the screen's style (thin light outlines, light grey translucent buttons). Every stick and
# button stays where the original has it, so the screen's callout lines still point at them.
# All artwork is drawn here from shapes and a system font; nothing of the game's art is copied.
#
# Used by gen_hud.py: draw() returns the overlay (upright, 2048x2048 RGBA) and the rectangles it covers.
import math
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

S = 4                      # supersampling
N = 2048
FONT = r"C:\Windows\Fonts\segoeuib.ttf"

LINE = (247, 251, 247, 150)          # the original's outline colour
LINE2 = (247, 251, 247, 70)
BTN_TOP, BTN_BOTTOM = (226, 227, 226), (168, 169, 168)
BTN_A = 165
INK = (72, 74, 76, 235)

def font(px):
    return ImageFont.truetype(FONT, max(1, int(px)))

def spline(pts, n=12):
    """Closed Catmull-Rom curve through pts."""
    out = []
    k = len(pts)
    for i in range(k):
        p0, p1, p2, p3 = pts[i - 1], pts[i], pts[(i + 1) % k], pts[(i + 2) % k]
        for j in range(n):
            t = j / n
            t2, t3 = t * t, t * t * t
            out.append(tuple(0.5 * ((2 * p1[c]) + (-p0[c] + p2[c]) * t + (2 * p0[c] - 5 * p1[c] + 4 * p2[c] - p3[c]) * t2 +
                                    (-p0[c] + 3 * p1[c] - 3 * p2[c] + p3[c]) * t3) for c in (0, 1)))
    return out

def mirror(half, cx):
    """half: points from the top centre down the left side to the bottom centre."""
    right = [(2 * cx - x, y) for x, y in reversed(half[1:-1])]
    return half + right

class Canvas:
    def __init__(s, w, h):
        s.w, s.h = w, h
        s.img = Image.new('RGBA', (w * S, h * S), (0, 0, 0, 0))
    def layer(s):
        return Image.new('RGBA', s.img.size, (0, 0, 0, 0))
    def add(s, l):
        s.img.alpha_composite(l)
    def outline(s, pts, color=LINE, width=1.6, closed=True):
        l = s.layer(); d = ImageDraw.Draw(l)
        p = [(x * S, y * S) for x, y in pts]
        d.line(p + ([p[0]] if closed else []), fill=color, width=int(width * S), joint='curve')
        s.add(l)
    def ring(s, cx, cy, r, color=LINE, width=1.4):
        l = s.layer(); d = ImageDraw.Draw(l)
        d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], outline=color, width=int(width * S))
        s.add(l)
    def shape(s, draw_mask, alpha=BTN_A, top=BTN_TOP, bottom=BTN_BOTTOM, box=None, rim=True):
        """Fill a mask drawn by draw_mask(ImageDraw, scale) with the button gradient."""
        m = Image.new('L', s.img.size, 0)
        draw_mask(ImageDraw.Draw(m))
        y0, y1 = box if box else (0, s.h)
        yy = np.arange(s.img.size[1], dtype=np.float32)[:, None] / S
        t = np.clip((yy - y0) / max(1, (y1 - y0)), 0, 1)
        col = np.array(top, np.float32) * (1 - t[..., None]) + np.array(bottom, np.float32) * t[..., None]
        col = np.broadcast_to(col, (s.img.size[1], s.img.size[0], 3))
        a = np.asarray(m, np.float32) / 255 * alpha
        l = Image.fromarray(np.dstack([col, a]).astype(np.uint8), 'RGBA')
        if rim:                                     # a soft dark edge under, a light edge over
            sh = Image.new('RGBA', s.img.size, (0, 0, 0, 0))
            sh.putalpha(m.filter(ImageFilter.GaussianBlur(1.2 * S)).point(lambda v: v * 90 // 255))
            s.img.alpha_composite(sh, (0, int(1.2 * S)))
        s.add(l)
        if rim:
            edge = m.filter(ImageFilter.MaxFilter(3)).point(lambda v: v)
            inner = m.filter(ImageFilter.MinFilter(int(1.2 * S) | 1))
            e = np.clip(np.asarray(edge, np.int32) - np.asarray(inner, np.int32), 0, 255).astype(np.uint8)
            el = Image.new('RGBA', s.img.size, (250, 252, 250, 0)); el.putalpha(Image.fromarray(e).point(lambda v: v * 120 // 255))
            s.add(el)
    def disk(s, cx, cy, r, **k):
        s.shape(lambda d: d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=255), box=(cy - r, cy + r), **k)
    def rrect(s, box, radius, **k):
        x0, y0, x1, y1 = box
        s.shape(lambda d: d.rounded_rectangle([x0 * S, y0 * S, x1 * S, y1 * S], radius=radius * S, fill=255), box=(y0, y1), **k)
    def poly(s, pts, box, **k):
        s.shape(lambda d: d.polygon([(x * S, y * S) for x, y in pts], fill=255), box=box, **k)
    def text(s, cx, cy, t, px, fill=INK):
        l = s.layer(); d = ImageDraw.Draw(l)
        d.text((cx * S, cy * S), t, font=font(px * S), fill=fill, anchor='mm')
        s.add(l)
    def draw(s):
        return ImageDraw.Draw(s.img)
    def result(s):
        return s.img.resize((s.w, s.h), Image.LANCZOS)

# ---- pieces --------------------------------------------------------------------------------------
def stick(c, cx, cy, ring_r, cap_r):
    c.ring(cx, cy, ring_r, LINE2, 1.2)
    c.disk(cx, cy, cap_r)
    c.ring(cx, cy, cap_r * 0.62, (110, 112, 114, 110), 1.3)        # the concave top

def dpad_cross(c, cx, cy, arm, half, round_=3):
    pts = []
    for ax, ay in ((0, -1), (1, 0), (0, 1), (-1, 0)):
        pass
    a, b = arm, half
    poly = [(cx - b, cy - a), (cx + b, cy - a), (cx + b, cy - b), (cx + a, cy - b), (cx + a, cy + b), (cx + b, cy + b),
            (cx + b, cy + a), (cx - b, cy + a), (cx - b, cy + b), (cx - a, cy + b), (cx - a, cy - b), (cx - b, cy - b)]
    c.poly(poly, (cy - a, cy + a))
    d = c.draw()
    for dx, dy in ((0, -1), (1, 0), (0, 1), (-1, 0)):              # small arrows on the arms
        tx, ty = cx + dx * a * 0.62, cy + dy * a * 0.62
        e = half * 0.42
        tri = [(tx + dx * e, ty + dy * e), (tx - dy * e - dx * e * 0.4, ty + dx * e - dy * e * 0.4), (tx + dy * e - dx * e * 0.4, ty - dx * e - dy * e * 0.4)]
        d.polygon([(x * S, y * S) for x, y in tri], fill=(110, 112, 114, 150))

def trigger_piece(w, h, label):
    """Vertical trigger, as the original LT/RT pieces (w x h)."""
    c = Canvas(w, h)
    c.rrect((2, 2, w - 2, h - 2), min(w, h) * 0.35)
    c.text(w / 2, h * 0.64, label, w * 0.34)
    return c.result()

def bumper_piece(w, h, label):
    c = Canvas(w, h)
    c.rrect((2, 2, w - 2, h - 2), (h - 4) / 2)
    c.text(w / 2, h / 2, label, h * 0.5)
    return c.result()

def ps_pill(w, h, label):
    c = Canvas(w, h)
    c.rrect((2, 2, w - 2, h - 2), min(8, h / 3))
    c.text(w / 2, h / 2, label, h * 0.52)
    return c.result()

# ---- Xbox Series ----------------------------------------------------------------------------------
def xbox_pad(w, h):
    """419 x 302; positions are those of the original's sticks and buttons."""
    c = Canvas(w, h)
    cx = 210
    half = [(cx, 16), (160, 13), (118, 8), (84, 10), (56, 22), (36, 44), (22, 82), (12, 132), (6, 188), (8, 240),
            (20, 280), (42, 298), (68, 296), (92, 276), (114, 246), (140, 222), (176, 212), (cx, 210)]
    body = spline(mirror(half, cx))
    c.outline(body, LINE, 1.8)
    inner = [(x + (cx - x) * 0.035, y + (150 - y) * 0.035) for x, y in body]
    c.outline(inner, LINE2, 1.0)
    # bumpers along the top
    for sgn in (-1, 1):
        pts = [(cx + sgn * (cx - x), y) for x, y in ((54, 24), (80, 12), (118, 9), (152, 14))]
        c.outline(spline(pts + pts[::-1][1:-1], 6)[:len(pts) * 6 - 5], LINE2, 1.4, closed=False)
    # sticks, D-pad
    c.ring(90, 65, 41, LINE2, 1.2); stick(c, 90, 65, 36, 27)
    c.ring(151, 142, 50, LINE2, 1.2)
    c.disk(151, 142, 42, alpha=70)
    dpad_cross(c, 151, 142, 34, 11)
    c.ring(272, 140, 50, LINE2, 1.2); stick(c, 272, 140, 44, 27)
    # View, Xbox button, Menu, Share
    c.rrect((159, 63, 177, 77), 7)
    d = c.draw(); k = S
    d.rectangle([164 * k, 66 * k, 170 * k, 71 * k], outline=INK, width=int(1.1 * k))
    d.rectangle([166.5 * k, 68.5 * k, 172.5 * k, 73.5 * k], fill=(200, 201, 200, 200), outline=INK, width=int(1.1 * k))
    c.disk(212, 68, 15)
    c.ring(212, 68, 9, (90, 92, 94, 200), 1.6)
    c.rrect((247, 63, 265, 77), 7)
    for dy in (-2.6, 0, 2.6):
        d.line([251.5 * k, (70 + dy) * k, 260.5 * k, (70 + dy) * k], fill=INK, width=int(1.2 * k))
    c.rrect((205, 92, 219, 101), 4.5)
    # face buttons, letters in their colours
    for (bx, by), l, col in (((332, 39), 'Y', (214, 170, 20)), ((301, 70), 'X', (40, 110, 210)),
                             ((364, 70), 'B', (205, 50, 50)), ((334, 101), 'A', (60, 160, 50))):
        c.disk(bx, by, 15)
        c.text(bx, by - 0.5, l, 17, col + (240,))
    return c.result()

# ---- DualSense ------------------------------------------------------------------------------------
def ps_pad(w, h):
    """462 x 290; positions are those of the original's sticks and buttons."""
    c = Canvas(w, h)
    cx = 231
    half = [(cx, 24), (170, 24), (130, 16), (96, 12), (64, 18), (38, 38), (22, 72), (12, 120), (6, 178), (8, 232),
            (22, 268), (46, 288), (74, 284), (98, 262), (120, 234), (152, 216), (192, 208), (cx, 206)]
    body = spline(mirror(half, cx))
    c.outline(body, LINE, 1.8)
    inner = [(x + (cx - x) * 0.03, y + (150 - y) * 0.03) for x, y in body]
    c.outline(inner, LINE2, 1.0)
    for sgn in (-1, 1):                       # L1 / R1 humps
        pts = [(cx + sgn * (cx - x), y) for x, y in ((58, 20), (80, 10), (112, 8), (138, 16))]
        c.outline(spline(pts + pts[::-1][1:-1], 6)[:len(pts) * 6 - 5], LINE2, 1.4, closed=False)
    # touch pad, Create, Options, PS button, mute
    c.rrect((162, 34, 298, 88), 10, alpha=60)
    c.outline([(162, 34), (298, 34), (298, 88), (162, 88)], LINE2, 1.0)
    c.rrect((174, 94, 188, 112), 5)            # Create (the original's Select)
    d = c.draw(); k = S
    for ang in range(0, 360, 60):
        t = math.radians(ang)
        d.line([(181 + math.cos(t) * 2) * k, (103 + math.sin(t) * 2) * k, (181 + math.cos(t) * 4.5) * k, (103 + math.sin(t) * 4.5) * k],
               fill=INK, width=int(1.1 * k))
    c.rrect((268, 94, 282, 112), 5)            # Options (the original's Start)
    for dy in (-3, 0, 3):
        d.line([272 * k, (103 + dy) * k, 278 * k, (103 + dy) * k], fill=INK, width=int(1.2 * k))
    c.disk(231, 129, 13)
    c.ring(231, 129, 7, (90, 92, 94, 200), 1.6)
    c.rrect((224, 147, 238, 153), 3)            # mute
    # D-pad: four separate arrows
    for dx, dy in ((0, -1), (1, 0), (0, 1), (-1, 0)):
        tx, ty = 93 + dx * 24, 102 + dy * 24
        if dx == 0:
            pts = [(tx - 13, ty - 13 * dy * -1 if False else ty - 12), (tx + 13, ty - 12), (tx + 13, ty + 12), (tx - 13, ty + 12)]
            tip = (tx, ty - dy * 20)
            base = [(tx - 13, ty + dy * 14), (tx + 13, ty + dy * 14), (tx + 13, ty - dy * 4), tip, (tx - 13, ty - dy * 4)]
        else:
            tip = (tx - dx * 20, ty)
            base = [(tx + dx * 14, ty - 13), (tx + dx * 14, ty + 13), (tx - dx * 4, ty + 13), tip, (tx - dx * 4, ty - 13)]
        c.poly(base, (ty - 20, ty + 20))
        e = 4.5
        a0x, a0y = tx + dx * 4, ty + dy * 4
        tri = [(a0x + dx * e, a0y + dy * e), (a0x - dy * e - dx * e * 0.5, a0y + dx * e - dy * e * 0.5),
               (a0x + dy * e - dx * e * 0.5, a0y - dx * e - dy * e * 0.5)]
        d.polygon([(x * k, y * k) for x, y in tri], fill=(110, 112, 114, 160))
    # face buttons
    sym = INK; lw = int(1.8 * k)
    for (bx, by), name in (((367, 67), 'triangle'), ((329, 102), 'square'), ((406, 102), 'circle'), ((368, 137), 'cross')):
        c.disk(bx, by, 17)
        d = c.draw(); e = 7.5
        if name == 'triangle':
            p = [(bx, by - e), (bx + e * 0.95, by + e * 0.65), (bx - e * 0.95, by + e * 0.65)]
            d.line([(x * k, y * k) for x, y in p + p[:2]], fill=sym, width=lw, joint='curve')
        elif name == 'square':
            d.rectangle([(bx - 6.5) * k, (by - 6.5) * k, (bx + 6.5) * k, (by + 6.5) * k], outline=sym, width=lw)
        elif name == 'circle':
            d.ellipse([(bx - e) * k, (by - e) * k, (bx + e) * k, (by + e) * k], outline=sym, width=lw)
        else:
            d.line([(bx - 6.5) * k, (by - 6.5) * k, (bx + 6.5) * k, (by + 6.5) * k], fill=sym, width=lw)
            d.line([(bx - 6.5) * k, (by + 6.5) * k, (bx + 6.5) * k, (by - 6.5) * k], fill=sym, width=lw)
    # sticks
    for sx in (159, 301):
        c.ring(sx, 167, 40, LINE2, 1.2)
        stick(c, sx, 167, 36, 30)
    return c.result()

# ---- placement (upright atlas coordinates) -----------------------------------------------------------
# (rect it replaces, piece maker, where the piece goes); rects are the original pieces plus a margin.
def pieces():
    return [
        # Xbox 360 -> Xbox Series
        ((748, 764, 1175, 1074), lambda: xbox_pad(419, 302), (752, 768)),
        ((707, 741, 738, 795), lambda: trigger_piece(25, 48, 'LT'), (710, 744)),
        ((1186, 741, 1217, 795), lambda: trigger_piece(25, 48, 'RT'), (1189, 744)),
        ((664, 797, 739, 824), lambda: bumper_piece(69, 21, 'LB'), (667, 800)),
        ((1185, 797, 1261, 824), lambda: bumper_piece(70, 21, 'RB'), (1188, 800)),
        ((1461, 366, 1492, 420), lambda: trigger_piece(25, 48, 'RT'), (1464, 369)),
        ((1509, 366, 1540, 420), lambda: trigger_piece(25, 48, 'LT'), (1512, 369)),
        # PlayStation 3 -> DualSense
        ((86, 768, 545, 1066), lambda: ps_pad(462, 290), (90, 772)),
        ((33, 753, 97, 793), lambda: ps_pill(58, 34, 'L2'), (36, 756)),
        ((32, 794, 98, 823), lambda: ps_pill(60, 24, 'L1'), (35, 796)),
        ((545, 753, 609, 793), lambda: ps_pill(59, 34, 'R2'), (547, 756)),
        ((545, 794, 609, 823), lambda: ps_pill(59, 24, 'R1'), (547, 796)),
        ((1265, 366, 1330, 420), lambda: ps_pill(59, 34, 'R2'), (1268, 383)),
        ((1349, 366, 1413, 420), lambda: ps_pill(58, 34, 'L2'), (1352, 383)),
    ]

def draw():
    overlay = Image.new('RGBA', (N, N), (0, 0, 0, 0))
    rects = []
    for rect, make, at in pieces():
        im = make()
        overlay.alpha_composite(im, at)
        rects.append(rect)
    # the DualSense body's rect stops short of the R2/R1 pieces; its right edge is covered by theirs
    rects.append((545, 824, 556, 1066))
    return overlay, rects
