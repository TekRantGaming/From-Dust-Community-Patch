# Small DXT5 (BC3) encoder and DDS header writer, numpy based. Good enough for UI glyphs.
import struct
import numpy as np

def _565(c):
    c = np.clip(c, 0, 255).astype(np.int32)
    return ((c[..., 0] >> 3) << 11) | ((c[..., 1] >> 2) << 5) | (c[..., 2] >> 3)

def _from565(v):
    r = (v >> 11) & 31; g = (v >> 5) & 63; b = v & 31
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], -1).astype(np.float32)

def encode_dxt5(img):
    """img: HxWx4 uint8 RGBA (rows in memory order). Returns BC3 bytes."""
    h, w = img.shape[:2]
    bh, bw = max(1, (h + 3) // 4), max(1, (w + 3) // 4)
    pad = np.zeros((bh * 4, bw * 4, 4), np.uint8)
    pad[:h, :w] = img
    if h < 4: pad[h:, :w] = img[-1:]          # replicate edges for tiny mips
    if w < 4: pad[:, w:] = pad[:, w - 1:w]
    blk = pad.reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * bw, 16, 4).astype(np.float32)
    n = blk.shape[0]
    # ---- alpha: 8-value mode, a0 = max, a1 = min
    al = blk[..., 3]
    a0 = al.max(1); a1 = al.min(1)
    same = a0 == a1
    a0i = a0.astype(np.int32); a1i = a1.astype(np.int32)
    a1i = np.where(same & (a0i > 0), a0i - 1, a1i)
    a0i = np.where(same & (a0i == 0), 1, a0i)
    pal = np.stack([a0i, a1i] + [((7 - k) * a0i + k * a1i) / 7.0 for k in range(1, 7)], 1).astype(np.float32)   # n x 8
    ai = np.abs(al[:, :, None] - pal[:, None, :]).argmin(2)      # n x 16, index into palette order
    abits = np.zeros(n, np.uint64)
    for p in range(16):
        abits |= ai[:, p].astype(np.uint64) << np.uint64(3 * p)
    # ---- colour: endpoints from the bounding box of the visible pixels along its diagonal
    rgb = blk[..., :3]
    vis = (blk[..., 3] > 16)[..., None]
    anyv = vis.any(1)
    lo = np.where(anyv, np.where(vis, rgb, 1e9).min(1), rgb.min(1))
    hi = np.where(anyv, np.where(vis, rgb, -1e9).max(1), rgb.max(1))
    # orient the box along the dominant correlation: project onto (hi - lo) and take extremes
    axis = hi - lo
    mean = (lo + hi) / 2
    proj = ((rgb - mean[:, None, :]) * axis[:, None, :]).sum(2)
    proj = np.where(vis[..., 0] | ~anyv, proj, 0)
    imax = proj.argmax(1); imin = proj.argmin(1)
    c0 = rgb[np.arange(n), imax]; c1 = rgb[np.arange(n), imin]
    # inset slightly
    inset = (c0 - c1) / 32.0
    c0 = c0 - inset; c1 = c1 + inset
    e0 = _565(c0); e1 = _565(c1)
    p0 = _from565(e0); p1 = _from565(e1)
    cpal = np.stack([p0, p1, (2 * p0 + p1) / 3, (p0 + 2 * p1) / 3], 1)   # n x 4 x 3
    ci = ((rgb[:, :, None, :] - cpal[:, None, :, :]) ** 2).sum(3).argmin(2)
    cbits = np.zeros(n, np.uint32)
    for p in range(16):
        cbits |= ci[:, p].astype(np.uint32) << np.uint32(2 * p)
    out = bytearray()
    for i in range(n):
        out += struct.pack('<BB', a0i[i], a1i[i])
        out += int(abits[i]).to_bytes(6, 'little')
        out += struct.pack('<HHI', int(e0[i]), int(e1[i]), int(cbits[i]))
    return bytes(out)

def dds_header(w, h, mips):
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000
    hdr = struct.pack('<4sIIIIIII44x', b'DDS ', 124, flags, h, w, max(1, w // 4) * max(1, h // 4) * 16, 0, mips)
    pf = struct.pack('<II4sIIIII', 32, 4, b'DXT5', 0, 0, 0, 0, 0)
    caps = struct.pack('<IIIII', 0x1000 | 0x8 | 0x400000, 0, 0, 0, 0)
    return hdr + pf + caps
