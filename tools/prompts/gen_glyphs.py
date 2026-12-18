# Draws From Dust button-prompt atlases in the layout of the game's XNA_ButtonPad texture
# (256x256 DXT5, 9 mips, stored upside down), for two styles:
#   xbox        - Xbox Series style: dark buttons with coloured A/B/X/Y, View/Menu icons
#   playstation - PlayStation 5 style: cross/circle/square/triangle, L1/R1/L2/R2, Create/Options
# All artwork is drawn here from simple shapes and a system font; nothing is copied.
#
#   python -I gen_glyphs.py <outdir>
# writes FromDust.CommunityPatch.prompts-xbox.dds, FromDust.CommunityPatch.prompts-playstation.dds and PNG previews.
import os, sys, math, struct
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import dxt

S = 4                      # supersampling
N = 256
FONT = r"C:\Windows\Fonts\segoeuib.ttf"
if not os.path.exists(FONT):
    FONT = r"C:\Windows\Fonts\arialbd.ttf"

# Glyph cells in the game's texture (storage coordinates, y down in memory; the image is shown
# flipped vertically). Measured from the original atlas. (x0, y0, x1, y1), exclusive ends.
CELLS = {
    'back':      (0, 6, 46, 36),
    'start':     (46, 6, 92, 36),
    'hold':      (94, 0, 128, 44),     # face button + "HOLD" caption
    'lt':        (128, 2, 188, 62),
    'rt':        (190, 2, 250, 62),
    'lb':        (0, 42, 62, 70),
    'rb':        (64, 42, 124, 70),
    'dpad_down': (0, 72, 59, 132),
    'dpad_up':   (59, 72, 118, 132),
    'dpad_left': (118, 72, 177, 132),
    'dpad_right':(177, 72, 236, 132),
    'x':         (0, 131, 60, 192),
    'y':         (60, 131, 120, 192),
    'rs':        (120, 133, 179, 193),
    'ls':        (179, 133, 238, 193),
    'a':         (0, 193, 60, 255),
    'b':         (60, 193, 120, 255),
    'guide':     (120, 193, 180, 255),
    'dpad':      (180, 195, 239, 255),
}

def font(px):
    return ImageFont.truetype(FONT, int(px))

def rgba(c, a=255):
    c = c.lstrip('#')
    return tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) + (a,)

# ---- primitives (drawn on a supersampled tile in normal orientation) ----------------------------
def tile(w, h):
    return Image.new('RGBA', (w * S, h * S), (0, 0, 0, 0))

def shadowed(img, blur=2.5, alpha=150, dy=1.5):
    """Soft drop shadow under the drawn shape, like the original glyphs have."""
    a = img.split()[3]
    sh = Image.new('RGBA', img.size, (0, 0, 0, 0))
    sh.putalpha(a.point(lambda v: v * alpha // 255))
    sh = sh.filter(ImageFilter.GaussianBlur(blur * S))
    out = Image.new('RGBA', img.size, (0, 0, 0, 0))
    out.alpha_composite(sh, (0, int(dy * S)))
    out.alpha_composite(img)
    return out

def disk(img, cx, cy, r, top='#4a4d52', bottom='#1b1c1f', rim='#9a9ea6', rimw=1.6):
    """Round button: vertical gradient body with a light rim."""
    w, h = img.size
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    d = np.sqrt((xx - cx) ** 2 + (yy - cy) ** 2)
    t = np.clip((yy - (cy - r)) / (2 * r), 0, 1)[..., None]
    c0 = np.array(rgba(top)[:3], np.float32); c1 = np.array(rgba(bottom)[:3], np.float32)
    body = c0 * (1 - t) + c1 * t
    rimc = np.array(rgba(rim)[:3], np.float32)
    rw = rimw * S
    inrim = (d > r - rw)[..., None]
    col = np.where(inrim, rimc, body)
    a = np.clip(r + 0.5 * S - d, 0, S) / S          # antialiased edge
    arr = np.dstack([col, a[..., None] * 255]).astype(np.uint8)
    layer = Image.fromarray(arr, 'RGBA')
    img.alpha_composite(layer)

def rounded(img, box, radius, fill, outline=None, width=0):
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([v * S for v in box], radius=radius * S, fill=fill, outline=outline, width=int(width * S))

def text(img, cx, cy, s, px, fill):
    d = ImageDraw.Draw(img)
    f = font(px * S)
    d.text((cx * S, cy * S), s, font=f, fill=fill, anchor='mm')

def gloss(img, box, radius):
    """Faint highlight on the upper half."""
    x0, y0, x1, y1 = box
    hl = Image.new('RGBA', img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(hl)
    d.rounded_rectangle([x0 * S + S, y0 * S + S, x1 * S - S, (y0 + (y1 - y0) * 0.5) * S], radius=radius * S, fill=(255, 255, 255, 38))
    img.alpha_composite(hl)

# ---- glyphs ----------------------------------------------------------------------------------
def face(w, h, sym, color, style):
    img = tile(w, h)
    cx, cy, r = w * S / 2, h * S / 2 - 0.5 * S, (min(w, h) / 2 - 3.5) * S
    disk(img, cx, cy, r)
    g = img
    d = ImageDraw.Draw(g)
    c = rgba(color)
    k = r / S
    lw = max(2, int(k * 0.2)) * S
    if style == 'xbox':
        text(g, w / 2, h / 2 - 1.5, sym, k * 1.25, c)
    elif sym == 'cross':
        e = k * 0.46 * S
        d.line([cx - e, cy - e, cx + e, cy + e], fill=c, width=lw)
        d.line([cx - e, cy + e, cx + e, cy - e], fill=c, width=lw)
    elif sym == 'circle':
        e = k * 0.48 * S
        d.ellipse([cx - e, cy - e, cx + e, cy + e], outline=c, width=lw)
    elif sym == 'square':
        e = k * 0.42 * S
        d.rectangle([cx - e, cy - e, cx + e, cy + e], outline=c, width=lw)
    elif sym == 'triangle':
        e = k * 0.52 * S
        pts = [(cx, cy - e), (cx + e * 0.95, cy + e * 0.62), (cx - e * 0.95, cy + e * 0.62)]
        d.line(pts + [pts[0], pts[1]], fill=c, width=lw, joint='curve')
    gloss(g, (w / 2 - k, h / 2 - k, w / 2 + k, h / 2 + k), k)
    return shadowed(g)

def stick(w, h, label):
    img = tile(w, h)
    cx, cy, r = w * S / 2, h * S / 2, (min(w, h) / 2 - 3.5) * S
    disk(img, cx, cy, r, top='#3c3f44', bottom='#18191c')
    d = ImageDraw.Draw(img)
    e = r * 0.72
    d.ellipse([cx - e, cy - e, cx + e, cy + e], outline=rgba('#5c6068'), width=int(1.4 * S))
    text(img, w / 2, h / 2 - 1, label, (r / S) * (0.9 if len(label) < 2 else 0.72), rgba('#f2f2f2'))
    return shadowed(img)

def dpad(w, h, which):
    img = tile(w, h)
    cx, cy, r = w * S / 2, h * S / 2, (min(w, h) / 2 - 3.5) * S
    disk(img, cx, cy, r, top='#3c3f44', bottom='#18191c')
    d = ImageDraw.Draw(img)
    a, b = r * 0.62, r * 0.2          # cross arm length, half width
    base = rgba('#6d7179'); hot = rgba('#ffffff')
    arms = {'up': (cx - b, cy - a, cx + b, cy), 'down': (cx - b, cy, cx + b, cy + a),
            'left': (cx - a, cy - b, cx, cy + b), 'right': (cx, cy - b, cx + a, cy + b)}
    d.rounded_rectangle([cx - b, cy - a, cx + b, cy + a], radius=b * 0.35, fill=base)
    d.rounded_rectangle([cx - a, cy - b, cx + a, cy + b], radius=b * 0.35, fill=base)
    if which in arms:
        d.rounded_rectangle(list(arms[which]), radius=b * 0.35, fill=hot)
    return shadowed(img)

def pill(w, h, label=None, icon=None, px=None):
    """Bumper or small system button: rounded bar with a label or an icon."""
    img = tile(w, h)
    box = (2, 3, w - 2, h - 4)
    rounded(img, box, (h - 7) / 2, rgba('#2c2e33'), outline=rgba('#9a9ea6'), width=1.2)
    gloss(img, box, (h - 7) / 2)
    d = ImageDraw.Draw(img)
    c = rgba('#f2f2f2')
    cx, cy = w * S / 2, (h / 2 - 0.5) * S
    if label:
        text(img, w / 2, h / 2 - 1, label, px or (h * 0.55), c)
    elif icon == 'menu':                       # three lines
        for k in (-1, 0, 1):
            y = cy + k * 4.2 * S
            d.rounded_rectangle([cx - 8 * S, y - 1.1 * S, cx + 8 * S, y + 1.1 * S], radius=S, fill=c)
    elif icon == 'view':                       # two overlapping windows
        d.rectangle([cx - 7 * S, cy - 6 * S, cx + 3 * S, cy + 2 * S], outline=c, width=int(1.6 * S))
        d.rectangle([cx - 3 * S, cy - 2 * S, cx + 7 * S, cy + 6 * S], fill=rgba('#2c2e33'), outline=c, width=int(1.6 * S))
    elif icon == 'options':                    # three short lines, PlayStation Options
        for k in (-1, 0, 1):
            y = cy + k * 3.8 * S
            d.rounded_rectangle([cx - 5 * S, y - 1 * S, cx + 5 * S, y + 1 * S], radius=S, fill=c)
        text(img, w / 2, h / 2 - 1, '', 8, c)
    elif icon == 'create':                     # small burst of lines, PlayStation Create
        for ang in range(0, 360, 45):
            t = math.radians(ang)
            d.line([cx + math.cos(t) * 3 * S, cy + math.sin(t) * 3 * S, cx + math.cos(t) * 7 * S, cy + math.sin(t) * 7 * S], fill=c, width=int(1.6 * S))
    return shadowed(img, blur=1.5)

def trigger(w, h, label):
    """Trigger: rounded shape wider at the top, label in the lower part."""
    img = tile(w, h)
    m = 4
    hl = Image.new('RGBA', img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(hl)
    pts = [(m + 4, m + 2), (w - m - 4, m + 2), (w - m, h * 0.42), (w - m - 2, h - m - 2), (m + 2, h - m - 2), (m, h * 0.42)]
    d.polygon([(x * S, y * S) for x, y in pts], fill=rgba('#2c2e33'), outline=rgba('#9a9ea6'), width=int(1.4 * S))
    hl = hl.filter(ImageFilter.GaussianBlur(0.6 * S))
    img.alpha_composite(hl)
    gloss(img, (m + 2, m + 2, w - m - 2, h - m - 2), 6)
    text(img, w / 2, h * 0.58, label, h * 0.36, rgba('#f2f2f2'))
    return shadowed(img)

def home(w, h, style):
    img = tile(w, h)
    cx, cy, r = w * S / 2, h * S / 2, (min(w, h) / 2 - 3.5) * S
    disk(img, cx, cy, r, top='#3c3f44', bottom='#18191c')
    d = ImageDraw.Draw(img)
    c = rgba('#f2f2f2')
    e = r * 0.42
    if style == 'playstation':
        text(img, w / 2, h / 2 - 1, 'PS', (r / S) * 0.8, c)
    else:                                      # a plain home symbol
        d.polygon([(cx, cy - e), (cx + e, cy), (cx + e * 0.7, cy), (cx + e * 0.7, cy + e * 0.8),
                   (cx - e * 0.7, cy + e * 0.8), (cx - e * 0.7, cy), (cx - e, cy)], fill=c)
    return shadowed(img)

def hold(w, h, glyph):
    """Face button with a HOLD caption above it, as the original."""
    img = tile(w, h)
    btn = glyph.resize((32 * S, 32 * S), Image.LANCZOS)
    img.alpha_composite(btn, ((w * S - btn.width) // 2, h * S - btn.height))
    cap = tile(w, h)
    text(cap, w / 2, 5.5, 'HOLD', 9.5, rgba('#ffffff'))
    out = Image.new('RGBA', img.size, (0, 0, 0, 0))
    a = cap.split()[3].filter(ImageFilter.MaxFilter(5))
    outline = Image.new('RGBA', img.size, (0, 0, 0, 255)); outline.putalpha(a)
    out.alpha_composite(img); out.alpha_composite(outline); out.alpha_composite(cap)
    return out

def build(style):
    glyph = {}
    def put(name, im):
        glyph[name] = im
    if style == 'playstation':
        fb = {'a': ('cross', '#8fb4ee'), 'b': ('circle', '#ff7b8a'), 'x': ('square', '#ea9ed9'), 'y': ('triangle', '#44d6b9')}
    else:
        fb = {'a': ('A', '#5dc24a'), 'b': ('B', '#ef4747'), 'x': ('X', '#4a8cf0'), 'y': ('Y', '#f5c623')}
    for k, (sym, col) in fb.items():
        x0, y0, x1, y1 = CELLS[k]
        put(k, face(x1 - x0, y1 - y0, sym, col, style))
    lab = {'playstation': ('L1', 'R1', 'L2', 'R2', 'L3', 'R3'), 'xbox': ('LB', 'RB', 'LT', 'RT', 'L', 'R')}[style]
    for k, l in zip(('lb', 'rb'), lab[:2]):
        x0, y0, x1, y1 = CELLS[k]; put(k, pill(x1 - x0, y1 - y0, label=l, px=15))
    for k, l in zip(('lt', 'rt'), lab[2:4]):
        x0, y0, x1, y1 = CELLS[k]; put(k, trigger(x1 - x0, y1 - y0, l))
    for k, l in zip(('ls', 'rs'), lab[4:6]):
        x0, y0, x1, y1 = CELLS[k]; put(k, stick(x1 - x0, y1 - y0, l))
    sysb = {'playstation': ('create', 'options'), 'xbox': ('view', 'menu')}[style]
    for k, ic in zip(('back', 'start'), sysb):
        x0, y0, x1, y1 = CELLS[k]; put(k, pill(x1 - x0, y1 - y0, icon=ic))
    for k, wh in (('dpad_up', 'up'), ('dpad_down', 'down'), ('dpad_left', 'left'), ('dpad_right', 'right'), ('dpad', 'none')):
        x0, y0, x1, y1 = CELLS[k]; put(k, dpad(x1 - x0, y1 - y0, wh))
    x0, y0, x1, y1 = CELLS['guide']; put('guide', home(x1 - x0, y1 - y0, style))
    # HOLD + the button the original shows there (X on Xbox, square on PlayStation)
    x0, y0, x1, y1 = CELLS['hold']
    sym, col = fb['x']
    put('hold', hold(x1 - x0, y1 - y0, face(40, 40, sym, col, style)))
    # Compose in normal (display) orientation: storage y0..y1 is display 256-y1..256-y0.
    atlas = Image.new('RGBA', (N * S, N * S), (0, 0, 0, 0))
    for k, im in glyph.items():
        x0, y0, x1, y1 = CELLS[k]
        atlas.alpha_composite(im, (x0 * S, (N - y1) * S))
    return atlas.resize((N, N), Image.LANCZOS)

def mips(img):
    """Box-filtered mip chain with premultiplied alpha, all levels as RGBA arrays (display orientation)."""
    a = np.asarray(img).astype(np.float32) / 255.0
    rgb, al = a[..., :3] * a[..., 3:4], a[..., 3:4]
    out = []
    while True:
        al_safe = np.where(al > 1e-6, al, 1)
        lvl = np.concatenate([np.where(al > 1e-6, rgb / al_safe, 0), al], axis=2)
        out.append((np.clip(lvl, 0, 1) * 255 + 0.5).astype(np.uint8))
        h, w = al.shape[:2]
        if h == 1 and w == 1:
            break
        rgb = rgb.reshape(h // 2, 2, w // 2, 2, 3).mean(axis=(1, 3))
        al = al.reshape(h // 2, 2, w // 2, 2, 1).mean(axis=(1, 3))
    return out

def main(outdir):
    os.makedirs(outdir, exist_ok=True)
    for style in ('xbox', 'playstation'):
        atlas = build(style)
        prev = Image.new('RGBA', atlas.size, (70, 110, 70, 255)); prev.alpha_composite(atlas)
        prev.resize((512, 512), Image.NEAREST).save(os.path.join(outdir, 'preview-%s.png' % style))
        levels = mips(atlas)
        data = b''.join(dxt.encode_dxt5(np.ascontiguousarray(l[::-1])) for l in levels)   # stored upside down
        path = os.path.join(outdir, 'FromDust.CommunityPatch.prompts-%s.dds' % style)
        open(path, 'wb').write(dxt.dds_header(N, N, len(levels)) + data)
        print(path, len(levels), len(data))

if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '..', '..', 'work', 'prompts', 'out'))
