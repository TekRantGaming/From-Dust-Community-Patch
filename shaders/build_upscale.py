# Compiles upscale.hlsl into src/upscale_shaders.h, with NIS's filter banks from third_party/nis/NIS_Config.h.
import glob, os, re, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
fxc = sorted(glob.glob(r'C:\Program Files (x86)\Windows Kits\10\bin\*\x64\fxc.exe'))[-1]
out = '// Made by shaders/build_upscale.py from upscale.hlsl (FSR 1: AMD, MIT licence; NIS: NVIDIA, MIT licence).\n'
out += '#pragma once\n#include <windows.h>\n'
for name, entry, target in (('g_upVS', 'VS', 'vs_3_0'), ('g_easuPS', 'EasuPS', 'ps_3_0'), ('g_rcasPS', 'RcasPS', 'ps_3_0'),
                            ('g_nisLumaPS', 'NisLumaPS', 'ps_3_0'), ('g_nisEdgePS', 'NisEdgePS', 'ps_3_0'),
                            ('g_nisScaleAPS', 'NisScaleAPS', 'ps_3_0'), ('g_nisScaleBPS', 'NisScaleBPS', 'ps_3_0')):
    b = os.path.join(here, '..', 'build', name + '.cso')
    asm = b[:-4] + '.asm'
    r = subprocess.run([fxc, '/nologo', '/O3', '/T', target, '/E', entry, '/Fo', b, '/Fc', asm,
                        os.path.join(here, 'upscale.hlsl')], capture_output=True, text=True)
    print(name, r.returncode, (r.stdout + r.stderr).strip()[-1500:])
    if r.returncode:
        sys.exit(1)
    print([x.strip() for x in open(asm) if 'approximately' in x])
    d = open(b, 'rb').read()
    out += 'alignas(4) static const BYTE %s[] = {\n' % name
    for i in range(0, len(d), 32):
        out += ','.join(map(str, d[i:i + 32])) + ',\n'
    out += '};\n'
cfg = open(os.path.join(here, '..', '..', 'third_party', 'nis', 'NIS_Config.h')).read()
for arr, cname in (('coef_scale', 'g_nisCoefScale'), ('coef_usm', 'g_nisCoefUsm')):
    m = re.search(r'constexpr float %s\[kPhaseCount\]\[kFilterSize\] = \{(.*?)\};' % arr, cfg, re.S)
    rows = re.findall(r'\{([^{}]*)\}', m.group(1))
    assert len(rows) == 64, (arr, len(rows))
    out += 'static const float %s[64][8] = {\n' % cname
    for r in rows:
        v = [x.strip() for x in r.split(',') if x.strip()]
        assert len(v) == 8
        out += '    {%s},\n' % ', '.join(v)
    out += '};\n'
open(os.path.join(here, '..', 'src', 'upscale_shaders.h'), 'w').write(out)
