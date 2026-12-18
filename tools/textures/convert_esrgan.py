# Converts Real-ESRGAN's realesr-general-x4v3.pth (SRVGGNetCompact: 64 features, 32 convolutions,
# PReLU, 4x by pixel shuffle) into FromDust.CommunityPatch.esrgan.bin for the texture builder.
#
# The .pth is a zip holding a pickle. It is read WITHOUT running anything it names: the unpickler
# below accepts only the handful of globals a plain state dict uses and maps each to a local stub;
# any other global stops the conversion.
#
# Output: "ESRG", u32 version 1, u32 layer count, then per layer: u32 in, u32 out, u32 has_prelu,
# float weights [out][in][3][3], float bias [out], float prelu [out] (when has_prelu).
import sys, zipfile, pickle, struct, io
import numpy as np

class StateDict(dict):
    pass                                       # takes the _metadata attribute torch adds

class Storage:
    def __init__(self, key, dtype): self.key, self.dtype = key, dtype

DTYPES = {'FloatStorage': np.float32, 'HalfStorage': np.float16}

def rebuild_tensor(storage, offset, size, stride, *rest):
    return ('tensor', storage, offset, tuple(size), tuple(stride))

class Safe(pickle.Unpickler):
    def find_class(self, module, name):
        if module == 'collections' and name == 'OrderedDict': return StateDict
        if module == 'torch._utils' and name == '_rebuild_tensor_v2': return rebuild_tensor
        if module == 'torch' and name in DTYPES: return name
        raise pickle.UnpicklingError('refused global %s.%s' % (module, name))
    def persistent_load(self, pid):
        kind, dtype, key, location, numel = pid
        assert kind == 'storage' and dtype in DTYPES, pid
        return Storage(key, DTYPES[dtype])

def load(path):
    z = zipfile.ZipFile(path)
    names = z.namelist()
    pkl = [n for n in names if n.endswith('data.pkl')][0]
    root = pkl[:-len('data.pkl')]
    obj = Safe(io.BytesIO(z.read(pkl))).load()
    def tensor(t):
        _, st, off, size, stride = t
        raw = np.frombuffer(z.read(root + 'data/' + st.key), dtype=st.dtype)
        a = np.lib.stride_tricks.as_strided(raw[off:], shape=size, strides=[s * raw.itemsize for s in stride])
        return np.array(a, dtype=np.float32)
    sd = obj.get('params_ema') or obj.get('params') or obj
    return {k: tensor(v) for k, v in sd.items()}

def main(src, dst):
    sd = load(src)
    convs = sorted({int(k.split('.')[1]) for k in sd if k.endswith('.bias')})
    layers = []
    for i in convs:
        w, b = sd['body.%d.weight' % i], sd['body.%d.bias' % i]
        a = sd.get('body.%d.weight' % (i + 1))
        prelu = a if a is not None and a.ndim == 1 else None
        layers.append((w, b, prelu))
    out = bytearray(b'ESRG' + struct.pack('<II', 1, len(layers)))
    for w, b, p in layers:
        o, i = w.shape[0], w.shape[1]
        assert w.shape[2:] == (3, 3)
        out += struct.pack('<III', i, o, p is not None)
        out += w.astype('<f4').tobytes() + b.astype('<f4').tobytes()
        if p is not None: out += p.astype('<f4').tobytes()
        print('layer %d -> %d%s' % (i, o, ' prelu' if p is not None else ''))
    open(dst, 'wb').write(out)
    print(len(layers), 'layers,', len(out), 'bytes')

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
