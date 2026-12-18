# Compiles esrgan.hlsl (three variants) into src/esrgan_shaders.h.
import glob, os, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
fxc = sorted(glob.glob(r'C:\Program Files (x86)\Windows Kits\10\bin\*\x64\fxc.exe'))[-1]
out = '// Made by shaders/build_esrgan.py from esrgan.hlsl (Real-ESRGAN network: BSD 3-Clause licence).\n'
out += '#pragma once\n#include <windows.h>\n'
for name, defs in (('g_esrFirstCS', ['/D', 'FIRST=1']), ('g_esrMidCS', []), ('g_esrLastCS', ['/D', 'LAST=1'])):
    b = os.path.join(here, '..', 'build', name + '.cso')
    asm = b[:-4] + '.asm'
    r = subprocess.run([fxc, '/nologo', '/O3', '/T', 'cs_5_0', '/E', 'main', '/Fo', b, '/Fc', asm] + defs +
                       [os.path.join(here, 'esrgan.hlsl')], capture_output=True, text=True)
    print(name, r.returncode, (r.stdout + r.stderr).strip()[-1500:])
    if r.returncode:
        sys.exit(1)
    d = open(b, 'rb').read()
    print(len(d), 'bytes')
    out += 'alignas(4) static const BYTE %s[] = {\n' % name
    for i in range(0, len(d), 32):
        out += ','.join(map(str, d[i:i + 32])) + ',\n'
    out += '};\n'
open(os.path.join(here, '..', 'src', 'esrgan_shaders.h'), 'w').write(out)
