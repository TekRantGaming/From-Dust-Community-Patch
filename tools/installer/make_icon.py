# Draws installer/installer.ico: a gold ring with a dust trail on the menus' deep blue (Pillow).
import math, os, sys
from PIL import Image, ImageDraw, ImageFilter

def draw(n):
    s = 4                                   # supersampled
    N = n * s
    im = Image.new('RGBA', (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    r = N * 0.22
    d.rounded_rectangle([0, 0, N - 1, N - 1], r, fill=(12, 30, 58, 255))
    glow = Image.new('RGBA', (N, N), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse([N * 0.18, N * 0.10, N * 0.95, N * 0.80], fill=(70, 130, 210, 90))
    glow = glow.filter(ImageFilter.GaussianBlur(N * 0.12))
    mask = Image.new('L', (N, N), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, N - 1, N - 1], r, fill=255)
    im.paste(Image.alpha_composite(im, glow), (0, 0), mask)
    d = ImageDraw.Draw(im)
    cx, cy, R, w = N * 0.5, N * 0.47, N * 0.25, max(2, N * 0.075)
    d.arc([cx - R, cy - R, cx + R, cy + R], 200, 520, fill=(240, 196, 120, 255), width=int(w))
    for i in range(9):                     # the trail of dust
        t = i / 8
        a = math.radians(200 - t * 70)
        rr = R + N * 0.05 + t * N * 0.14
        x, y = cx + math.cos(a) * rr, cy + math.sin(a) * rr + t * N * 0.08
        k = w * (0.55 - t * 0.4)
        d.ellipse([x - k, y - k, x + k, y + k], fill=(214, 170, 104, int(230 - t * 150)))
    return im.resize((n, n), Image.LANCZOS)

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', '..', 'installer', 'installer.ico')
big = draw(256)
big.save(out, sizes=[(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48), (64, 64), (256, 256)], append_images=[draw(k) for k in (16, 20, 24, 32, 40, 48, 64)])
big.save(os.path.splitext(out)[0] + '-preview.png')
print('wrote', out)
