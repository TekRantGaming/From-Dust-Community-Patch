# LyN .feu = 0x20-byte LyN header + SWF with signature "UEF" (uncompressed). Lists tags.
import struct, sys
TAGS={0:'End',1:'ShowFrame',2:'DefineShape',4:'PlaceObject',5:'RemoveObject',6:'DefineBits',8:'JPEGTables',9:'SetBackgroundColor',10:'DefineFont',11:'DefineText',12:'DoAction',13:'DefineFontInfo',20:'DefineBitsLossless',21:'DefineBitsJPEG2',22:'DefineShape2',26:'PlaceObject2',28:'RemoveObject2',32:'DefineShape3',33:'DefineText2',34:'DefineButton2',35:'DefineBitsJPEG3',36:'DefineBitsLossless2',37:'DefineEditText',39:'DefineSprite',43:'FrameLabel',48:'DefineFont2',56:'ExportAssets',57:'ImportAssets',59:'DoInitAction',62:'DefineFontInfo2',69:'FileAttributes',70:'PlaceObject3',73:'DefineFontAlignZones',74:'CSMTextSettings',75:'DefineFont3',77:'Metadata',78:'DefineScalingGrid',82:'DoABC',83:'DefineShape4',86:'DefineSceneAndFrameLabelData',88:'DefineFontName'}
def swf(b):
    o=b.find(b'UEF'); s=b[o:]
    nbits=s[8]>>3; rect=(5+4*nbits+7)//8
    p=8+rect+4
    return s,p
def tags(s,p,end=None):
    end=end or len(s)
    while p<end:
        h=struct.unpack('<H',s[p:p+2])[0]; t=h>>6; l=h&0x3f; p+=2
        if l==0x3f: l=struct.unpack('<I',s[p:p+4])[0]; p+=4
        yield t,p,l
        p+=l
        if t==0: break
if __name__=='__main__':
    b=open(sys.argv[1],'rb').read(); s,p=swf(b)
    print('version',s[3],'len',struct.unpack('<I',s[4:8])[0], 'rect bytes', p)
    from collections import Counter
    c=Counter()
    for t,q,l in tags(s,p):
        c[TAGS.get(t,t)]+=1
        if t in (43,56,57): print(TAGS[t], s[q:q+l][:200])
    print(c)
