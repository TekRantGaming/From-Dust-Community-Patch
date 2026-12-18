# Reference (CPU, numpy) run of FromDust.CommunityPatch.esrgan.bin, to check the GPU builder against.
# esrgan_ref.py <model.bin> <in.png> <out4x.png> [out.npy]
import sys, struct
import numpy as np
from PIL import Image

def load(path):
    b = open(path, 'rb').read()
    assert b[:4] == b'ESRG'
    n = struct.unpack_from('<I', b, 8)[0]; o = 12; layers = []
    for _ in range(n):
        i, c, p = struct.unpack_from('<III', b, o); o += 12
        w = np.frombuffer(b, '<f4', c * i * 9, o).reshape(c, i, 3, 3); o += c * i * 36
        bias = np.frombuffer(b, '<f4', c, o); o += c * 4
        a = None
        if p: a = np.frombuffer(b, '<f4', c, o); o += c * 4
        layers.append((w, bias, a))
    return layers

def conv(x, w, b):                      # x [C,H,W], zero padding 1 (as PyTorch's padding=1)
    c, h, wd = x.shape
    xp = np.pad(x, ((0, 0), (1, 1), (1, 1)))
    out = np.empty((w.shape[0], h, wd), np.float32)
    out[:] = b[:, None, None]
    for dy in range(3):
        for dx in range(3):
            out += np.einsum('oi,ihw->ohw', w[:, :, dy, dx], xp[:, dy:dy + h, dx:dx + wd], optimize=True)
    return out

def run(layers, img):                   # img [3,H,W] in 0..1
    x = img
    for w, b, a in layers:
        x = conv(x, w, b)
        if a is not None: x = np.where(x >= 0, x, x * a[:, None, None])
    c, h, wd = x.shape                 # 48 = 3 * 4 * 4: pixel shuffle
    x = x.reshape(3, 4, 4, h, wd).transpose(0, 3, 1, 4, 2).reshape(3, h * 4, wd * 4)
    return x + np.repeat(np.repeat(img, 4, 1), 4, 2)

if __name__ == '__main__':
    layers = load(sys.argv[1])
    im = np.asarray(Image.open(sys.argv[2]).convert('RGB'), np.float32).transpose(2, 0, 1) / 255
    out = run(layers, im)
    if len(sys.argv) > 4: np.save(sys.argv[4], out)
    Image.fromarray((np.clip(out, 0, 1) * 255 + 0.5).astype(np.uint8).transpose(1, 2, 0)).save(sys.argv[3])
