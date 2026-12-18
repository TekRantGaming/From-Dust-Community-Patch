# Minimal AS2 (AVM1) disassembler for DoAction / DoInitAction / sprite-embedded actions in .feu movies.
import struct, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from feu import swf, tags
OPS={0x04:'nextFrame',0x05:'prevFrame',0x06:'play',0x07:'stop',0x0a:'add',0x0b:'sub',0x0c:'mul',0x0d:'div',0x0e:'eq',0x0f:'lt',0x10:'and',0x11:'or',0x12:'not',0x13:'strEq',0x17:'pop',0x18:'toInt',0x1c:'getVar',0x1d:'setVar',0x20:'setTarget2',0x21:'strAdd',0x22:'getProp',0x23:'setProp',0x26:'trace',0x3a:'delete',0x3b:'delete2',0x3c:'defLocal',0x3d:'callFunc',0x3e:'return',0x3f:'mod',0x40:'new',0x41:'defLocal2',0x42:'initArray',0x43:'initObject',0x44:'typeof',0x47:'add2',0x48:'lt2',0x49:'eq2',0x4c:'pushDup',0x4e:'getMember',0x4f:'setMember',0x50:'incr',0x51:'decr',0x52:'callMethod',0x53:'newMethod',0x54:'instanceOf',0x60:'bitAnd',0x66:'strictEq',0x67:'gt',0x87:'storeReg',0x88:'constPool',0x81:'gotoFrame',0x8c:'gotoLabel',0x96:'push',0x99:'jump',0x9d:'if',0x9b:'defFunc',0x8e:'defFunc2',0x9f:'gotoFrame2',0x94:'with',0x8b:'setTarget'}
def dis(code, out, depth=0):
    pool=[]; p=0
    while p<len(code):
        op=code[p]; p+=1
        if op==0: out.append('  '*depth+'end'); break
        ln=0; data=b''
        if op>=0x80: ln=struct.unpack('<H',code[p:p+2])[0]; p+=2; data=code[p:p+ln]; p+=ln
        name=OPS.get(op,hex(op)); arg=''
        if op==0x88:
            n=struct.unpack('<H',data[:2])[0]; pool=data[2:].split(b'\0')[:n]; arg='%d strings'%n
            dis.pool=pool
        elif op==0x96:
            q=0; a=[]
            while q<len(data):
                t=data[q]; q+=1
                if t==0: e=data.index(b'\0',q); a.append(repr(data[q:e].decode('latin1'))); q=e+1
                elif t==1: a.append('%g'%struct.unpack('<f',data[q:q+4])[0]); q+=4
                elif t in(2,3): a.append(['null','undef'][t-2])
                elif t==4: a.append('r%d'%data[q]); q+=1
                elif t==5: a.append(str(bool(data[q]))); q+=1
                elif t==6: a.append('%g'%struct.unpack('<d',data[q+4:q+8]+data[q:q+4])[0]); q+=8
                elif t==7: a.append(str(struct.unpack('<i',data[q:q+4])[0])); q+=4
                elif t==8: i=data[q]; q+=1; a.append('"%s"'%dis.pool[i].decode('latin1') if i<len(dis.pool) else 'c%d'%i)
                elif t==9: i=struct.unpack('<H',data[q:q+2])[0]; q+=2; a.append('"%s"'%dis.pool[i].decode('latin1') if i<len(dis.pool) else 'c%d'%i)
                else: a.append('?%d'%t); break
            arg=' '.join(a)
        elif op in (0x8c,): arg=data.split(b'\0')[0].decode('latin1')
        elif op in (0x99,0x9d): arg=str(struct.unpack('<h',data)[0])
        elif op==0x8e:
            fn=data[:data.index(b'\0')]; arg='function '+fn.decode('latin1')
            body=struct.unpack('<H',data[-2:])[0]
            out.append('  '*depth+name+' '+arg+' {'); 
            sub=code[p:p+body]; p+=body; dis(sub+b'\0',out,depth+1); out.append('  '*depth+'}'); continue
        elif op==0x9b:
            fn=data[:data.index(b'\0')]; arg='function '+fn.decode('latin1')
            body=struct.unpack('<H',data[-2:])[0]
            out.append('  '*depth+name+' '+arg+' {'); sub=code[p:p+body]; p+=body; dis(sub+b'\0',out,depth+1); out.append('  '*depth+'}'); continue
        out.append('  '*depth+name+' '+arg)
dis.pool=[]
def actions(s,p,end=None,path='root'):
    for t,q,l in tags(s,p,end):
        if t==12: yield path,s[q:q+l]
        elif t==59: yield path+'/init%d'%struct.unpack('<H',s[q:q+2])[0], s[q+2:q+l]
        elif t==39:
            sid=struct.unpack('<H',s[q:q+2])[0]
            yield from actions(s,q+4,q+l,path+'/sprite%d'%sid)
        elif t==26:
            pass
if __name__=='__main__':
    b=open(sys.argv[1],'rb').read(); s,p=swf(b)
    for path,code in actions(s,p):
        out=[]; dis.pool=[]
        try: dis(code,out)
        except Exception as e: out.append('ERR %r'%e)
        print('=====',path); print('\n'.join(out))
