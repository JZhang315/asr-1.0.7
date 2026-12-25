"""Minimal reader/writer for the OLE compound files that Altium uses (.SchDoc, .PcbDoc). Pure Python."""
import struct
FREE,END,FATS=0xFFFFFFFF,0xFFFFFFFE,0xFFFFFFFD

def write(path,streams):
    """streams: {'Storage/Stream' or 'Stream': bytes}"""
    # ---- directory tree
    ent=[dict(name='Root Entry',type=5,data=b'',kids=[])]
    stor={}
    for full,data in streams.items():
        parts=full.split('/'); par=0
        for i,p in enumerate(parts[:-1]):
            k='/'.join(parts[:i+1])
            if k not in stor:
                stor[k]=len(ent); ent.append(dict(name=p,type=1,data=b'',kids=[])); ent[par]['kids'].append(stor[k])
            par=stor[k]
        ent[par]['kids'].append(len(ent)); ent.append(dict(name=parts[-1],type=2,data=data,kids=[]))
    for e in ent: e.update(left=FREE,right=FREE,child=FREE,color=1,start=END if e['type']!=1 else 0,size=0)
    def tree(ids):          # balanced search tree; only the deepest, incomplete level is red
        ids=sorted(ids,key=lambda i:(len(ent[i]['name']),ent[i]['name'].upper())); n=len(ids); full=0
        while (1<<(full+1))-1<=n: full+=1
        def rec(a,b,d):
            if a>=b: return FREE
            m=(a+b)//2; i=ids[m]; ent[i]['color']=0 if d>=full else 1
            ent[i]['left']=rec(a,m,d+1); ent[i]['right']=rec(m+1,b,d+1); return i
        return rec(0,n,0)
    for e in ent:
        if e['kids']: e['child']=tree(e['kids'])
    # ---- data
    sect=[]; fat=[]
    def put(b):
        if not b: return END
        s=len(sect); n=(len(b)+511)//512
        for i in range(n): sect.append(b[i*512:i*512+512].ljust(512,b'\0')); fat.append(s+i+1 if i<n-1 else END)
        return s
    mini=bytearray(); mfat=[]
    for e in ent[1:]:
        if e['type']!=2: continue
        d=e['data']; e['size']=len(d)
        if not d: continue
        if len(d)>=4096: e['start']=put(d)
        else:
            s=len(mfat); n=(len(d)+63)//64; e['start']=s
            mfat+=[s+i+1 for i in range(n-1)]+[END]; mini+=d.ljust(n*64,b'\0')
    ent[0]['start']=put(bytes(mini)); ent[0]['size']=len(mini)
    mfb=b''.join(struct.pack('<I',x) for x in mfat+[FREE]*(-len(mfat)%128)); ms=put(mfb)
    db=b''
    while len(ent)%4: ent.append(None)
    for e in ent:
        if e is None: db+=b'\0'*68+struct.pack('<III',FREE,FREE,FREE)+b'\0'*48; continue
        nm=e['name'].encode('utf-16le')+b'\0\0'; assert len(nm)<=64,e['name']
        db+=nm.ljust(64,b'\0')+struct.pack('<HBBIII',len(nm),e['type'],e['color'],e['left'],e['right'],e['child'])+b'\0'*36+struct.pack('<IQ',e['start'],e['size'])
    ds=put(db)
    nf=1
    while (len(sect)+nf+127)//128>nf: nf+=1
    assert nf<=109; fs=len(sect); full=fat+[FATS]*nf; full+=[FREE]*(nf*128-len(full))
    raw=struct.pack(f'<{len(full)}I',*full)
    hdr=bytes.fromhex('d0cf11e0a1b11ae1')+b'\0'*16+struct.pack('<HHHHH',0x3E,3,0xFFFE,9,6)+b'\0'*6+struct.pack('<IIIIIIIII',0,nf,ds,0,4096,ms,len(mfb)//512,END,0)
    hdr+=struct.pack('<109I',*([fs+i for i in range(nf)]+[FREE]*(109-nf)))
    open(path,'wb').write(hdr+b''.join(sect)+raw)

def read(path):
    b=open(path,'rb').read(); u=lambda o,n=1:struct.unpack_from(f'<{n}I',b,o)
    ss=1<<struct.unpack_from('<H',b,30)[0]; sec=lambda i:b[(i+1)*ss:(i+2)*ss]; ds,=u(48); ms,=u(60); dif,=u(68)
    dl=[x for x in u(76,109) if x<FATS]
    while dif<FATS: q=struct.unpack(f'<{ss//4}I',sec(dif)); dl+=[x for x in q[:-1] if x<FATS]; dif=q[-1]
    fat=[x for i in dl for x in struct.unpack(f'<{ss//4}I',sec(i))]
    def chain(s):
        o=[]
        while s<FATS: o.append(sec(s)); s=fat[s]
        return b''.join(o)
    d=chain(ds); E=[d[i:i+128] for i in range(0,len(d),128)]; mf=chain(ms); mf=struct.unpack(f'<{len(mf)//4}I',mf)
    f=lambda e,o:struct.unpack_from('<I',e,o)[0]; root=chain(f(E[0],116)); out={}
    def data(e):
        s,n=f(e,116),f(e,120)
        if n>=4096: return chain(s)[:n]
        o=[]
        while s<FATS and n: o.append(root[s*64:s*64+64]); s=mf[s]
        return b''.join(o)[:n]
    def walk(i,pre):
        if i==FREE: return
        e=E[i]; n=struct.unpack_from('<H',e,64)[0]; nm=e[:n-2].decode('utf-16le'); walk(f(e,68),pre)
        if e[66]==2: out[pre+nm]=data(e)
        else: walk(f(e,76),pre+nm+'/')
        walk(f(e,72),pre)
    walk(f(E[0],76),''); return out

def block(b): return struct.pack('<I',len(b))+b
def blocks(d):
    i=0; o=[]
    while i+4<=len(d): n=struct.unpack_from('<I',d,i)[0]&0xFFFFFF; o.append(d[i+4:i+4+n]); i+=4+n
    return o
