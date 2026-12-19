# Compiles post.hlsl into src/post_shaders.h: each of the game's 18 versions of its last
# post-processing pass with less or no glow (bloom) and with or without its depth of field blur.
# With a folder of the game's shaders (<crc>.bin, as the game creates them) as the first argument it
# also checks that the original settings compile to the game's own instructions.
import glob, os, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
fxc = sorted(glob.glob(r'C:\Program Files (x86)\Windows Kits\10\bin\*\x64\fxc.exe'))[-1]
build = os.path.join(here, '..', 'build', 'post')
os.makedirs(build, exist_ok=True)

# The game's versions: size in bytes, CRC-32 of the bytecode, and the parts it has (see post.hlsl).
GAME = [
    (940, 0x05223987, 'REFR GLOW SAT'),
    (988, 0x118d85a8, 'REFR GLOW BOX'),
    (764, 0x13a287fb, 'GLOW ZOOM'),
    (876, 0x30e5a65f, 'REFR BOX'),
    (1140, 0x3a2ab4c2, 'REFR GLOW REM ZOOM SAT'),
    (828, 0x469b0b59, 'REFR SAT'),
    (924, 0x57396632, 'REFR GLOW ZOOM'),
    (780, 0x5ee737da, 'GLOW SAT'),
    (1088, 0x6c7b6ec6, 'REFR GLOW BOX ZOOM'),
    (712, 0x7a489dbf, 'REFR'),
    (1040, 0x8f8c6c0a, 'REFR GLOW ZOOM SAT'),
    (924, 0x95061889, 'REFR GLOW REM'),
    (828, 0x969b7582, 'GLOW BOX'),
    (1088, 0xa903a519, 'REFR GLOW BOX SAT'),
    (1188, 0xb173dbb2, 'REFR GLOW BOX ZOOM SAT'),
    (812, 0xc3fcbd3c, 'REFR ZOOM'),
    (824, 0xc59dccea, 'REFR GLOW'),
    (664, 0xff73660d, 'GLOW'),
]
PARTS = ('REFR', 'GLOW', 'BOX', 'REM', 'ZOOM', 'SAT')
BLOOM = (('1', '100'), ('0.5', '50'), ('0', '0'))


def instructions(path):
    return [l.strip() for l in open(path, encoding='latin-1') if l.startswith('    ') and not l.startswith('    //')]


def compile(name, defines):
    cso = os.path.join(build, name + '.cso')
    args = [fxc, '/nologo', '/O3', '/T', 'ps_3_0', '/E', 'Composite', '/Fo', cso, '/Fc', cso[:-4] + '.asm']
    for k, v in defines.items():
        args += ['/D', '%s=%s' % (k, v)]
    r = subprocess.run(args + [os.path.join(here, 'post.hlsl')], capture_output=True, text=True)
    if r.returncode:
        sys.exit('%s: %s' % (name, (r.stdout + r.stderr).strip()[-600:]))
    return open(cso, 'rb').read(), cso[:-4] + '.asm'


def disassemble(code, out):
    import ctypes
    d3dc = ctypes.WinDLL('d3dcompiler_47.dll')
    blob = ctypes.c_void_p()
    if d3dc.D3DDisassemble(code, len(code), 0, None, ctypes.byref(blob)):
        sys.exit('D3DDisassemble failed')
    vt = ctypes.cast(ctypes.cast(blob, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
    ptr = ctypes.WINFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)(vt[3])(blob)
    size = ctypes.WINFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p)(vt[4])(blob)
    open(out, 'w').write(ctypes.string_at(ptr, size).decode('latin-1'))


game_dir = sys.argv[1] if len(sys.argv) > 1 else None
blobs = {}          # bytecode -> name, so that equal shaders are stored once
rows = []
for size, crc, parts in GAME:
    has = parts.split()
    base = {p: '1' if p in has else '0' for p in PARTS}
    if game_dir:
        _, asm = compile('check_%08x' % crc, dict(base, BLOOM='1', DOF='1'))
        mine = os.path.join(build, 'game_%08x.asm' % crc)
        disassemble(open(os.path.join(game_dir, '%08x.bin' % crc), 'rb').read(), mine)
        if instructions(asm) != instructions(mine):
            sys.exit('%08x (%s) does not compile to the game\'s shader' % (crc, parts))
        print('%08x %-24s same as the game\'s' % (crc, parts))
    row = []
    for bloom, btag in BLOOM:
        for dof in ('1', '0'):
            glow = 'GLOW' in has and bloom != '0'
            if (bloom == '1' or 'GLOW' not in has) and dof == '1':
                row.append('nullptr')                          # the game's own
                continue
            d = dict(base, GLOW='1' if glow else '0', BLOOM=bloom if glow else '1', DOF=dof)
            code, _ = compile('p%08x_b%s_d%s' % (crc, btag, dof), d)
            if code not in blobs:
                blobs[code] = 'g_post%d' % len(blobs)
            row.append(blobs[code])
    rows.append((size, crc, parts, row))

out = '// Made by shaders/build_post.py from post.hlsl.\n#pragma once\n#include <windows.h>\n'
for code, name in blobs.items():
    out += 'alignas(4) static const BYTE %s[] = {\n' % name
    for i in range(0, len(code), 32):
        out += ','.join(map(str, code[i:i + 32])) + ',\n'
    out += '};\n'
out += '// The game\'s versions of its last pass, and what to use instead:\n'
out += '// [glow original / half / off][depth of field on / off], nullptr for the game\'s own.\n'
out += 'struct PostVersion { DWORD size, crc; const BYTE* to[3][2]; };\n'
out += 'static const PostVersion g_post[] = {\n'
for size, crc, parts, row in rows:
    pairs = ', '.join('{ %s, %s }' % (row[i], row[i + 1]) for i in (0, 2, 4))
    out += '    { %d, 0x%08x, { %s } },   // %s\n' % (size, crc, pairs, parts)
out += '};\n'
open(os.path.join(here, '..', 'src', 'post_shaders.h'), 'w').write(out)
print(len(rows), 'versions,', len(blobs), 'shaders')
