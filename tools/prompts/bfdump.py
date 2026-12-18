import sys,struct
p=sys.argv[1]; E0=int(sys.argv[2],16) if len(sys.argv)>2 else 0x1440
f=open(p,'rb'); d=f.read(0x2000)
for k in range(5):
    E=E0+k*0xC8
    b=d[E:E+0xC8]
    name=b[0xc:0x4c].split(b'\0')[0].strip(b'\x7f')
    print(hex(E), name, [hex(x) for x in struct.unpack('<3I',b[:12])], [hex(x) for x in struct.unpack('<31I',b[0x4c:0xc8])])
