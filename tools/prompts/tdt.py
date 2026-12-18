# LyN .PC.tdt texture <-> DDS/PNG. Layout seen: 0x20 header, u32 2, u8 fmt(0x0b), u8 mips, u16 0,
# u8 0x0b, u8 1, u16 width, u16 height, then DXT5 mip chain from offset 0x2e.
import struct, io, sys
from PIL import Image
def parse(b):
    fmt, mips = b[0x24], b[0x25]
    w, h = struct.unpack('<HH', b[0x2a:0x2e])
    return dict(fmt=fmt, mips=mips, w=w, h=h, off=0x2e)
def mip_sizes(w,h,n):
    out=[]
    for i in range(n):
        out.append(max(1,(w+3)//4)*max(1,(h+3)//4)*16); w=max(1,w//2); h=max(1,h//2)
    return out
def dds_header(w,h,mips,four=b'DXT5'):
    hdr = struct.pack('<4sIIIIIII44x', b'DDS ',124,0x1|0x2|0x4|0x1000|0x20000,h,w,max(1,w//4)*max(1,h//4)*16,0,mips)
    pf = struct.pack('<II4sIIIII',32,4,four,0,0,0,0,0)
    caps = struct.pack('<IIIII',0x1000|0x8|0x400000,0,0,0,0)
    return hdr+pf+caps
def to_image(b):
    p=parse(b); n=mip_sizes(p['w'],p['h'],1)[0]
    dds = dds_header(p['w'],p['h'],1)+b[p['off']:p['off']+n]
    return Image.open(io.BytesIO(dds)).convert('RGBA'), p
if __name__=='__main__':
    b=open(sys.argv[1],'rb').read(); im,p=to_image(b); print(p, len(b)-p['off'], sum(mip_sizes(p['w'],p['h'],p['mips'])))
    im.save(sys.argv[2])
