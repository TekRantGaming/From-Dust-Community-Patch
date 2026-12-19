# Compiles post.hlsl into src/post_shaders.h: the game's last post-processing pass with less or no
# glow (bloom) and with or without its depth of field blur. The original (BLOOM=1, DOF=1) is built to
# build/post_original.asm only, to compare with the game's.
import glob, os, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
fxc = sorted(glob.glob(r'C:\Program Files (x86)\Windows Kits\10\bin\*\x64\fxc.exe'))[-1]
build = os.path.join(here, '..', 'build')
os.makedirs(build, exist_ok=True)
out = '// Made by shaders/build_post.py from post.hlsl.\n#pragma once\n#include <windows.h>\n'
names = []
for bloom, btag in (('1', '100'), ('0.5', '50'), ('0', '0')):
    for dof in ('1', '0'):
        name = 'post_bloom%s_dof%s' % (btag, dof)
        b = os.path.join(build, name + '.cso')
        asm = b[:-4] + '.asm'
        r = subprocess.run([fxc, '/nologo', '/O3', '/T', 'ps_3_0', '/E', 'Composite', '/D', 'BLOOM=' + bloom, '/D', 'GLOW=' + ('0' if bloom == '0' else '1'), '/D', 'DOF=' + dof,
                            '/Fo', b, '/Fc', asm, os.path.join(here, 'post.hlsl')], capture_output=True, text=True)
        print(name, r.returncode, (r.stdout + r.stderr).strip()[-600:])
        if r.returncode:
            sys.exit(1)
        print(' ', [x.strip() for x in open(asm) if 'approximately' in x])
        if bloom == '1' and dof == '1':
            continue                                   # the game's own
        d = open(b, 'rb').read()
        out += 'alignas(4) static const BYTE g_%s[] = {\n' % name
        for i in range(0, len(d), 32):
            out += ','.join(map(str, d[i:i + 32])) + ',\n'
        out += '};\n'
        names.append((btag, dof, name))
out += '// [bloom 100 / 50 / 0][depth of field 1 / 0], nullptr for the game\'s own\n'
out += 'static const BYTE* const g_post[3][2] = {\n'
for btag in ('100', '50', '0'):
    row = []
    for dof in ('1', '0'):
        n = next((x[2] for x in names if x[0] == btag and x[1] == dof), None)
        row.append('g_' + n if n else 'nullptr')
    out += '    { %s },\n' % ', '.join(row)
out += '};\n'
open(os.path.join(here, '..', 'src', 'post_shaders.h'), 'w').write(out)
