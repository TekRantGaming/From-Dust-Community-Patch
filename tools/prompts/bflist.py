# Lists a LyN "ABE" bigfile: index, key, offset, size, name.
import sys,struct
def entries(p):
    f=open(p,'rb'); h=f.read(0x40)
    hv=struct.unpack('<16I',h); n=hv[9]
    f.seek(0x1440); f.read(8)
    out=[]
    for i in range(n):
        b=f.read(0xC8)
        name=b[4:0x44].split(b'\0')[0].strip(b'\x7f').decode('latin1')
        idx,size,t,unk,key,z,off=struct.unpack('<7I',b[0x58:0x74])
        out.append((idx,key,off,size,name))
    return out
if __name__=='__main__':
    for e in entries(sys.argv[1]): print("%5d %08x %10x %9d %s"%e)
