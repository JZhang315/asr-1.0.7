"""KiCad board -> native Altium .PcbDoc. Starts from a blank board saved by Altium and fills in outline, rules, nets, parts and copper."""
import pcbnew,struct,re,math,uuid,sys,os
from common import *
import ole
K=os.path.join(T,'..','..','kicad','b7-phone-bridge-cyw20721.kicad_pcb'); b=pcbnew.LoadBoard(K)
S=ole.read(os.path.join(T,'blank.PcbDoc'))
OX=OY=1000.0                                  # board corner on the Altium sheet, mil
raw=lambda mm:int(round(mm/25.4*1e7))          # Altium unit: 1/10000 mil
X=lambda x:raw(x)+int(OX*1e4); Y=lambda y:raw(BH-y)+int(OY*1e4)
mil=lambda r:f'{r/1e4:.4f}'.rstrip('0').rstrip('.')+'mil'
mm=lambda v:mil(raw(v)); iu=lambda v:v/1e6
exp=lambda a:' '+re.sub(r'E([+-])(\d+)$',lambda m:f'E{m[1]}{int(m[2]):04d}',f'{a:.14E}')
TOP,BOT,TOVL,BOVL,TPST,TSLD,KEEP,MULTI=1,32,33,34,35,37,56,74; M13,M15=69,71
LN={1:'TOP',32:'BOTTOM',33:'TOPOVERLAY',34:'BOTTOMOVERLAY',35:'TOPPASTE',37:'TOPSOLDER',56:'KEEPOUT',69:'MECHANICAL13',71:'MECHANICAL15'}
def v7(l): return 0x0100FFFF if l==32 else 0x01000000+l if l<32 else 0x01020000+l-56 if 57<=l<=72 else {33:0x01030006,34:0x01030007,35:0x01030008,37:0x0103000A,56:0x0103000D,74:0x0103000F}[l]
NO=0xFFFF
nets=sorted({p.GetNetname() for p in b.GetPads() if p.GetNetname()}); NI={n:i for i,n in enumerate(nets)}
net=lambda n:NI.get(n,NO)
def com(layer,n=NO,comp=NO,poly=NO,flags=0x0C): return struct.pack('<BHHHHI',layer,flags,n,poly,comp,0xFFFFFFFF)
rec={k:[] for k in('Pads','Vias','Tracks','Arcs','Texts','Fills','Regions','Shape')}
def track(l,x1,y1,x2,y2,w,n=NO,comp=NO): rec['Tracks'].append(b'\x04'+ole.block(com(l,n,comp)+struct.pack('<iiiii',X(x1),Y(y1),X(x2),Y(y2),raw(w))+struct.pack('<hihIB3x',0,0,0,v7(l),0)))
def arc(l,cx,cy,r,a,e,w,n=NO,comp=NO): rec['Arcs'].append(b'\x01'+ole.block(com(l,n,comp)+struct.pack('<iiiddi',X(cx),Y(cy),raw(r),a,e,raw(w))+struct.pack('<hiBIB3x',0,0,0,v7(l),0)))
def fill(l,x1,y1,x2,y2,comp=NO): rec['Fills'].append(b'\x06'+ole.block(com(l,NO,comp)+struct.pack('<iiiid',X(x1),Y(max(y1,y2)),X(x2),Y(min(y1,y2)),0.0)+struct.pack('<iBIB3x',0,0,v7(l),0)))
def region(l,pts,holes=(),n=NO,comp=NO,poly=NO,sub=-1,flags=0x0C,extra=''):
    q=f'V7_LAYER={LN[l]}|NAME= |KIND=0|SUBPOLYINDEX={sub}|UNIONINDEX=0|ARCRESOLUTION=0.5mil|ISSHAPEBASED=FALSE|CAVITYHEIGHT=0mil{extra}'.encode()+b'\0'
    h=com(l,n,comp,poly,flags)+struct.pack('<BHBB',0,len(holes),0,0)+ole.block(q)
    xy=lambda ps:struct.pack('<I',len(ps))+b''.join(struct.pack('<dd',float(X(x)),float(Y(y))) for x,y in ps)
    rec['Regions'].append(b'\x0b'+ole.block(h+xy(pts)+b''.join(xy(o) for o in holes)))
    loop=list(pts)+[pts[0]]
    s=struct.pack('<I',len(loop)-1)+b''.join(struct.pack('<Biiiiidd',0,X(x),Y(y),0,0,0,0.0,0.0) for x,y in loop)
    rec['Shape'].append(b'\x0b'+ole.block(h+s+b''.join(xy(o) for o in holes)))
PADT=bytes.fromhex('00'*7+'a086010004 00a0860100400d0300400d030000000000409c00000000000000000000010100000000000000000000000000000f00030100000040 9c000000'.replace(' ',''))
def pad(num,x,y,sx,sy,shape,rot,layer,n,comp,hole=0,slot=0,plated=True,corner=50,tent=0,paste=None):
    """shape 1 round/obround, 2 rectangle, 9 rounded rectangle"""
    lv=layer==MULTI; base=1 if shape==9 else shape
    m=com(layer,net(n),comp,flags=0x0C|tent)+struct.pack('<ii',X(x),Y(y))+struct.pack('<iiiiiii',*([raw(sx),raw(sy)]*3),raw(hole))+bytes([base]*3)+struct.pack('<dB',rot%360,plated)
    e=bytearray(133)                          # offsets 61..193 of the record, layout of a real Altium pad
    def put(o,f,*v): struct.pack_into('<'+f,e,o-61,*v)
    put(67,'B',1); put(68,'ihiii',100000,4,100000,200000,200000); put(86,'ii',raw(paste) if paste is not None else 0,0); put(96,'9B',1,1,1,1,1,2 if paste is not None else 1,1,1,1)
    put(114,'I',v7(layer)); put(126,'16s',uuid.uuid5(uuid.NAMESPACE_URL,f'b7pad{comp}/{num}/{x}/{y}').bytes_le); put(142,'16s',uuid.uuid5(uuid.NAMESPACE_URL,f'b7fp{comp}').bytes_le)
    put(162,'ii',0x7FFFFFFF,0x7FFFFFFF); put(170,'BBB',0,1,18); put(185,'B',1 if lv else 3)
    ss=b''
    if shape==9 or slot:
        ss=struct.pack('<58i',*([raw(sx)]*29+[raw(sy)]*29))+bytes([base]*29)+b'\0'+bytes([2 if slot else 0])+struct.pack('<id',raw(slot),0.0)+struct.pack('<64i',*[0]*64)
        rd=shape==9; ss+=bytes([rd])+bytes([9 if rd else 1]*32)+bytes([corner if rd else 0]*32)+b'\0'*32+struct.pack('<II',1,15)+struct.pack('<BBBBBiiBB',4,0,128,1,shape,raw(sx),raw(sy),corner if rd else 0,0)
    s=lambda t:ole.block(bytes([len(t)])+cp(t))
    rec['Pads'].append(b'\x02'+s(num)+s('')+s('|&|0')+ole.block(b'\0')+ole.block(m+bytes(e))+ole.block(ss))
def via(x,y,d,h,n):
    v=bytearray(321); p=lambda o,f,*a:struct.pack_into('<'+f,v,o,*a)
    v[:13]=com(MULTI,net(n),flags=0x0C|0x60); p(13,'iiiiBB',X(x),Y(y),raw(d),raw(h),1,32); p(32,'ibxiii',100000,4,100000,200000,200000); p(31,'B',0); p(54,'i',0)
    p(61,'IBBB',0x01010101,1,1,1); p(74,'B',0); p(75,'32i',*[raw(d)]*32); p(203,'I',v7(MULTI)); p(242,'i',0); p(254,'B',42)
    p(259,'16s',uuid.uuid5(uuid.NAMESPACE_URL,f'b7via{x}/{y}').bytes_le); p(275,'16s',uuid.uuid5(uuid.NAMESPACE_URL,'b7via').bytes_le); p(291,'ii',0x7FFFFFFF,0x7FFFFFFF); p(304,'I',30); p(308,'B',9); p(320,'B',1)
    rec['Vias'].append(b'\x03'+ole.block(bytes(v)))
wide=[]
def text(l,s,x,y,h,w,rot=0,comp=NO,des=0,cmt=0,mirror=0):
    """x,y = lower left corner of the text"""
    t=bytearray(252); p=lambda o,f,*a:struct.pack_into('<'+f,t,o,*a); fn='Arial'.encode('utf-16le')
    t[:13]=com(l,NO,comp); p(13,'iii',X(x),Y(y),raw(h)); p(27,'dBi',float(rot),mirror,raw(w)); p(40,'BB',cmt,des); t[46:56]=fn; p(115,'I',len(wide)); p(132,'B',3); p(133,'iiiii',0,10500000,2100000,200000,200000)
    p(157,'BBBB',0,1,0,0); t[161:171]=fn; p(225,'BI',1,v7(l)); p(244,'ii',X(x),Y(y))
    rec['Texts'].append(b'\x05'+ole.block(bytes(t))+ole.block(bytes([len(s)])+cp(s))); wide.append(s)
twidth=lambda s,h:(len(s)-.33)*h
# ------------------------------------------------------------------ parts
polypts=lambda ch:[(iu(ch.CPoint(i).x),iu(ch.CPoint(i).y)) for i in range(ch.PointCount())]
comps=[]; FP=sorted(b.GetFootprints(),key=lambda f:(re.sub(r'\d','',f.GetReference()),int(re.sub(r'\D','',f.GetReference()))))
obst=[]                                       # rectangles the part names must keep clear of
for f in FP:
    for p in f.Pads():
        q=p.GetBoundingBox(); obst.append((iu(q.GetLeft())-.12,iu(q.GetTop())-.12,iu(q.GetRight())+.12,iu(q.GetBottom())+.12))
free=lambda r,L:0.25<r[0] and r[2]<BW-.25 and .25<r[1] and r[3]<BH-.25 and not any(r[0]<o[2] and o[0]<r[2] and r[1]<o[3] and o[1]<r[3] for o in L)
silk=[]
for f in FP:
    for g in f.GraphicalItems():
        if g.GetLayer()==pcbnew.F_SilkS and g.GetClass()=='MGRAPHIC':
            q=g.GetBoundingBox(); silk.append((iu(q.GetLeft()),iu(q.GetTop()),iu(q.GetRight()),iu(q.GetBottom())))
hidden=[]; names=[]
for ci,f in enumerate(FP):
    ref=f.GetReference(); d=PART[ref]; c=f.GetPosition(); cx,cy=iu(c.x),iu(c.y); rot=f.GetOrientationDegrees()%360
    lib=str(f.GetFPID().GetLibItemName()); kind=4 if ref=='AE1' else 0
    for p in f.Pads():
        px,py=iu(p.GetPosition().x),iu(p.GetPosition().y); sx,sy=iu(p.GetSize().x),iu(p.GetSize().y); a=p.GetOrientationDegrees()%360; n=p.GetNetname(); num=p.GetNumber(); sh=p.GetShape(); L=p.GetLayerSet()
        cu=L.Contains(pcbnew.F_Cu),L.Contains(pcbnew.B_Cu); th=p.GetAttribute() in(pcbnew.PAD_ATTRIB_PTH,pcbnew.PAD_ATTRIB_NPTH); bb=p.GetBoundingBox()
        if th:
            dx,dy=iu(p.GetDrillSize().x),iu(p.GetDrillSize().y); tent=0 if L.Contains(pcbnew.F_Mask) else 0x60; s=2 if sh==pcbnew.PAD_SHAPE_RECT else 1
            if p.GetAttribute()==pcbnew.PAD_ATTRIB_NPTH: pad(num,px,py,sx,sy,1,0,MULTI,'',ci,hole=dx,plated=False)
            elif abs(dx-dy)<1e-6: pad(num,px,py,sx,sy,s,a,MULTI,n,ci,hole=dx,tent=tent)
            else:
                if dy>dx: sx,sy,dx,dy,a=sy,sx,dy,dx,a+90
                pad(num,px,py,sx,sy,s,a,MULTI,n,ci,hole=dy,slot=dx,tent=tent)
            continue
        if not any(cu):                       # paste-only window
            fill(TPST,iu(bb.GetLeft()),iu(bb.GetTop()),iu(bb.GetRight()),iu(bb.GetBottom()),ci); continue
        lay=TOP if cu[0] else BOT; mask=L.Contains(pcbnew.F_Mask) or L.Contains(pcbnew.B_Mask); noPaste=-5.0 if not(L.Contains(pcbnew.F_Paste) or L.Contains(pcbnew.B_Paste)) else None
        tent=0 if mask else 0x60
        if sh==pcbnew.PAD_SHAPE_CUSTOM and ref=='U1':   # corner pins: rounded ends keep the gap between neighbours
            pad(num,px,py,iu(bb.GetWidth()),iu(bb.GetHeight()),1,0,lay,n,ci)
        elif sh==pcbnew.PAD_SHAPE_CUSTOM:               # heat tab of Q1: pad plus copper, mask and paste areas
            pad(num,px,py,sx,sy,2,a,lay,n,ci); ps=p.GetEffectivePolygon()
            for l2,nn in((TOP,net(n)),(TSLD,NO),(TPST,NO)): region(l2,polypts(ps.Outline(0)),n=nn,comp=ci)
        elif sh==pcbnew.PAD_SHAPE_ROUNDRECT: pad(num,px,py,sx,sy,9,a,lay,n,ci,corner=int(round(200*p.GetRoundRectRadiusRatio())),tent=tent,paste=noPaste)
        else: pad(num,px,py,sx,sy,{pcbnew.PAD_SHAPE_RECT:2}.get(sh,1),a,lay,n,ci,tent=tent,paste=noPaste)
    for g in f.GraphicalItems():
        l={pcbnew.F_SilkS:TOVL,pcbnew.F_Fab:M13,pcbnew.F_CrtYd:M15,pcbnew.F_Cu:TOP}.get(g.GetLayer())
        if l is None or g.GetClass()!='MGRAPHIC': continue
        s=g.GetShape(); w=max(iu(g.GetWidth()),.05); A,E=g.GetStart(),g.GetEnd()
        if s==pcbnew.SHAPE_T_SEGMENT: track(l,iu(A.x),iu(A.y),iu(E.x),iu(E.y),w,comp=ci)
        elif s==pcbnew.SHAPE_T_RECT:
            q=[(iu(v.x),iu(v.y)) for v in g.GetRectCorners()]
            for u,v in zip(q,q[1:]+q[:1]): track(l,*u,*v,w,comp=ci)
        elif s==pcbnew.SHAPE_T_CIRCLE: o=g.GetCenter(); arc(l,iu(o.x),iu(o.y),iu(g.GetRadius()),0,360,w,comp=ci)
        elif s==pcbnew.SHAPE_T_ARC:
            o=g.GetCenter(); an=lambda v:math.degrees(math.atan2(-(v.y-o.y),v.x-o.x))%360; m=g.GetArcMid(); a1,a2,am=an(A),an(E),an(m)
            if (am-a1)%360>(a2-a1)%360: a1,a2=a2,a1
            arc(l,iu(o.x),iu(o.y),iu(g.GetRadius()),a1,a2,w,comp=ci)
        elif s==pcbnew.SHAPE_T_POLY:           # stored relative to the part: turn, then move
            co,si=math.cos(math.radians(rot)),math.sin(math.radians(rot)); region(l,[(cx+x*co+y*si,cy-x*si+y*co) for x,y in polypts(g.GetPolyShape().Outline(0))],n=net('RF_ANT') if ref=='AE1' and l==TOP else NO,comp=ci)
    # part name on the silkscreen: first free place around the part, otherwise hidden (it is still on the assembly layer)
    cb=f.GetCourtyard(pcbnew.F_CrtYd).BBox(); L0,T0,R0,B0=(iu(v) for v in(cb.GetLeft(),cb.GetTop(),cb.GetRight(),cb.GetBottom())); found=None
    if ref=='AE1': found=None
    else:
        for h in(.8,.6):
            w=twidth(ref,h); mx,my=(L0+R0)/2,(T0+B0)/2; cand=[]
            for k in range(0,17):
                o=(k+1)//2*.25*(1 if k%2 else -1)
                cand+=[(mx-w/2+o,T0-.1,0),(mx-w/2+o,B0+.1+h,0),(L0-.1-w,my+h/2+o,0),(R0+.1,my+h/2+o,0),(L0-.1,my+w/2+o,90),(R0+.1+h,my+w/2+o,90)]
            cand=[(mx-w/2,my+h/2,0)]*(R0-L0>2.4 and B0-T0>2.4)+cand
            for x,y,r in cand:
                box=(x,y-h,x+w,y) if r==0 else (x-h,y-w,x,y)
                if free((box[0]-.05,box[1]-.05,box[2]+.05,box[3]+.05),obst+silk+names): found=(x,y,r,h); names.append(box); break
            if found: break
    if not found: hidden.append(ref)
    x,y,r,h=found or (L0,T0,0,.6); text(TOVL,ref,x,y,h,.12 if h>.7 else .1,r,ci,des=1); text(TOVL,d['val'],L0,B0+1,.6,.1,0,ci,cmt=1)
    aw,ah=R0-L0,B0-T0; h2=max(.25,min(1.0,.8*min(aw,ah),aw/len(ref)*.9)); vert=ah>1.6*aw
    if vert: h2=max(.25,min(1.0,.8*aw,ah/len(ref)*.9)); text(M13,'.Designator',cx+h2/2,cy+twidth(ref,h2)/2,h2,h2*.12,90,ci)
    else: text(M13,'.Designator',cx-twidth(ref,h2)/2,cy+h2/2,h2,h2*.12,0,ci)
    comps.append([('SELECTION','FALSE'),('LAYER','TOP'),('LOCKED','FALSE'),('POLYGONOUTLINE','FALSE'),('USERROUTED','TRUE'),('KEEPOUT','FALSE'),('PRIMITIVELOCK','TRUE'),('X',mil(X(cx))),('Y',mil(Y(cy))),
     ('PATTERN',lib),('NAMEON','TRUE' if found else 'FALSE'),('COMMENTON','FALSE'),('GROUPNUM',0),('COUNT',0),('ROTATION',exp(rot)),('NAMEAUTOPOSITION',0),('COMMENTAUTOPOSITION',0),('UNIONINDEX',0),('COMPONENTKIND',kind),('COMPONENTKINDVERSION2',kind),('CHANNELOFFSET',ci),
     ('SOURCEDESIGNATOR',ref),('SOURCEUNIQUEID','\\'+uid('sch'+ref+('2' if ref=='U5' else ''))),('SOURCEHIERARCHICALPATH',NAME),('SOURCEFOOTPRINTLIBRARY',NAME+'.PcbLib'),('SOURCECOMPONENTLIBRARY',NAME+'.SchLib'),('SOURCELIBREFERENCE',d['sym'].split(':')[1]),
     ('SOURCEDESCRIPTION',d['desc']),('FOOTPRINTDESCRIPTION',''),('SOURCECOMPLIBIDENTIFIERKIND',1),('SOURCECOMPLIBRARYIDENTIFIER',NAME+'.SchLib'),('UNIQUEID',uid('pcb'+ref)),('JUMPERSVISIBLE','TRUE')])
# ------------------------------------------------------------------ copper
for t in b.GetTracks():
    p=t.GetPosition()
    if t.GetClass()=='PCB_VIA': via(iu(p.x),iu(p.y),iu(t.GetWidth()),iu(t.GetDrill()),t.GetNetname())
    else: s,e=t.GetStart(),t.GetEnd(); track(TOP if t.GetLayer()==pcbnew.F_Cu else BOT,iu(s.x),iu(s.y),iu(e.x),iu(e.y),iu(t.GetWidth()),net(t.GetNetname()))
polys=[]
for z in b.Zones():
    if z.GetIsRuleArea(): continue
    l=TOP if z.GetLayerSet().Contains(pcbnew.F_Cu) else BOT; o=polypts(z.Outline().Outline(0)); q=[('SELECTION','FALSE'),('LAYER',LN[l]),('LOCKED','FALSE'),('POLYGONOUTLINE','FALSE'),('USERROUTED','TRUE'),('KEEPOUT','FALSE'),('UNIONINDEX',0),('PRIMITIVELOCK','TRUE'),('POLYGONTYPE','Polygon'),('POUROVER','TRUE'),('REMOVEDEAD','TRUE'),('GRIDSIZE','20mil'),('TRACKWIDTH','8mil'),('HATCHSTYLE','Solid'),('USEOCTAGONS','FALSE'),('MINPRIMLENGTH','3mil')]
    for i,(x,y) in enumerate(o+o[:1]): q+=[(f'KIND{i}',0),(f'VX{i}',mil(X(x))),(f'VY{i}',mil(Y(y))),(f'CX{i}','0mil'),(f'CY{i}','0mil'),(f'SA{i}',exp(0)),(f'EA{i}',exp(0)),(f'R{i}','0mil')]
    q+=[('SHELVED','FALSE'),('RESTORELAYER','UNKNOWN'),('RESTORENET',''),('REMOVEISLANDSBYAREA','TRUE'),('REMOVENECKS','TRUE'),('AREATHRESHOLD','5000000000.000000'),('ARCRESOLUTION','0.5mil'),('NECKWIDTHTHRESHOLD',mm(.2)),('POUROVERSTYLE',1),('NAME',','.join(str(ord(c)) for c in z.GetZoneName())),('POURINDEX',len(polys)),('IGNOREVIOLATIONS','FALSE'),('AUTONAME','FALSE'),('OPTIMALVOIDROTATION','TRUE'),('OBEYPOLYGONCUTOUT','TRUE'),('NET',net(z.GetNetname()))]
    fp=pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(pcbnew.F_Cu if l==TOP else pcbnew.B_Cu)); fp.Unfracture(pcbnew.SHAPE_POLY_SET.PM_FAST)
    for i,k in enumerate(sorted(range(fp.OutlineCount()),key=lambda k:-abs(fp.Outline(k).Area()))):
        region(l,polypts(fp.Outline(k)),[polypts(fp.Hole(k,j)) for j in range(fp.HoleCount(k))],poly=len(polys),sub=i)
    polys.append(q)
# keep-outs: isolation gap (nothing at all) and antenna area (no tracks, no vias)
for l in(TOP,BOT):
    region(l,[(0,ISO[0]+.6),(BW,ISO[0]+.6),(BW,ISO[1]-.6),(0,ISO[1]-.6)],flags=0x20C,extra='|KEEPOUTRESTRICTIONS=31')
    region(l,[(0,0),(ANT[2],0),(ANT[2],ANT[3]-.3),(0,ANT[3]-.3)],flags=0x20C,extra='|KEEPOUTRESTRICTIONS=3')
for f in b.GetFootprints():                  # keep-out areas that belong to a part (J3: no copper under the connector)
    for z in f.Zones():
        if z.GetIsRuleArea():
            for l in(TOP,BOT): region(l,polypts(z.Outline().Outline(0)),flags=0x20C,extra='|KEEPOUTRESTRICTIONS=3')
for d in b.GetDrawings():
    if d.GetClass()=='PCB_TEXT':              # silkscreen text, centred; on the bottom side mirrored
        p=d.GetPosition(); h=iu(d.GetTextSize().x); ls=d.GetText().split('\n'); y=iu(p.y)-(len(ls)-1)*h*.8
        for s in ls:
            m=d.GetLayer()==pcbnew.B_SilkS; text(BOVL if m else TOVL,s,iu(p.x)+(1 if m else -1)*twidth(s,h*.85)/2,y+h/2,h*.85,h*.13,0,mirror=int(m)); y+=h*1.6
# ------------------------------------------------------------------ board, nets, classes, rules
bd=S['Board6/Data'][4:-1].decode('latin1')
def outl(m):
    q=''; pts=[(0,BH),(BW,BH),(BW,0),(0,0),(0,BH)]
    for i,(x,y) in enumerate(pts): q+=f'|KIND{i}=0|VX{i}={mil(X(x))}|VY{i}={mil(Y(y))}|CX{i}=0mil|CY{i}=0mil|SA{i}={exp(0)}|EA{i}={exp(0)}|R{i}=0mil'
    return q
bd,k=re.subn(r'\|KIND0=0\|VX0=.*?\|R4=0mil',outl,bd,count=1); assert k==1
sub=lambda a,c,n=1:re.subn(a,c,bd)
for a,c in((r'\|ORIGINX=[^|]*',f'|ORIGINX={OX:g}mil'),(r'\|ORIGINY=[^|]*',f'|ORIGINY={OY:g}mil'),(r'\|DISPLAYUNIT=1','|DISPLAYUNIT=0'),(r'DIELHEIGHT=12\.6mil','DIELHEIGHT=59.4mil'),(r'NAME=Mechanical 13','NAME=Assembly Top'),(r'NAME=Mechanical 15','NAME=Courtyard Top')):
    bd,k=re.subn(a,c,bd); assert k,a
S['Board6/Data']=ole.block(bd.encode('latin1')+b'\0')
br=bytearray(S['BoardRegions/Data']); i=br.index(b'BENDINGLINECOUNT'); i=br.index(b'\0',i)+1; assert struct.unpack_from('<I',br,i)[0]==4
for j,(x,y) in enumerate(((0,BH),(BW,BH),(BW,0),(0,0))): struct.pack_into('<dd',br,i+4+16*j,float(X(x)),float(Y(y)))
S['BoardRegions/Data']=bytes(br)
S['FileHeaderSix']=S['FileHeaderSix'][:-38]+('{'+str(uuid.uuid5(uuid.NAMESPACE_URL,'b7-altium-board')).upper()+'}').encode()
def store(n,recs): S[n+'/Header']=struct.pack('<I',len(recs)); S[n+'/Data']=b''.join(recs)
base=lambda layer:[('SELECTION','FALSE'),('LAYER',layer),('LOCKED','FALSE'),('POLYGONOUTLINE','FALSE'),('USERROUTED','TRUE'),('KEEPOUT','FALSE'),('UNIONINDEX',0)]
store('Nets6',[ole.block(par(base('TOP')+[('PRIMITIVELOCK','FALSE'),('NAME',n),('VISIBLE','TRUE'),('COLOR',7709086),('LOOPREMOVAL','TRUE'),('OVERRIDECOLORFORDRAW','FALSE'),('UNIQUEID',uid('net'+n)),('JUMPERSVISIBLE','TRUE')])) for n in nets])
store('Components6',[ole.block(par(q)) for q in comps]); store('Polygons6',[ole.block(par(q)) for q in polys])
line=[n for n in nets if n.startswith('L_')]; other=[n for n in nets if not n.startswith('L_')]
cl=ole.blocks(S['Classes6/Data'])
for nm,kd,m in(('LINE',0,line),('SELV',0,other),('RF',0,[n for n in nets if n.startswith('RF_')]),(NAME,1,[f.GetReference() for f in FP])):
    cl.append(par(base('MULTILAYER')+[('NAME',nm),('KIND',kd),('SUPERCLASS','FALSE')]+[(f'M{i}',v) for i,v in enumerate(m)]+[('SELECTED','FALSE'),('SCHAUTOGENERATEDCLUSTER','FALSE'),('UNIQUEID',uid('class'+nm))]))
store('Classes6',[ole.block(c) for c in cl])
R=S['Rules6/Data']; i=0; rules=[]
while i<len(R): n=struct.unpack_from('<I',R,i+2)[0]; rules.append((R[i:i+2],R[i+6:i+6+n-1].decode('latin1'))); i+=6+n
out=[]
def edit(t,**k):
    for a,v in k.items():
        t,c=re.subn(rf'\|{a}=[^|]*',lambda m:f'|{a}={v}',t); assert c==1,(a,t)
    return t
for lead,t in rules:
    nm=re.search(r'\|NAME=([^|]*)',t)[1]
    if nm=='Clearance':
        gap=lambda n,pr,s1,s2,g,**k:out.append((lead,edit(t,NAME=n,PRIORITY=pr,SCOPE1EXPRESSION=s1,SCOPE2EXPRESSION=s2,GAP=mm(g),GENERICCLEARANCE=mm(g),UNIQUEID=uid('rule'+n),**k)))
        ANTS="InComponent('AE1')","InNet('RF_ANT') OR InNet('GND')"      # the antenna is one piece of copper: feed and ground are joined on purpose
        gap('Antenna_feed_joins_ground',1,*ANTS,0); gap('Isolation_LINE_to_USB_side',2,"InNetClass('LINE')","InNetClass('SELV')",4.0); gap('Q1_below_30V',3,"InComponent('Q1')",'All',.3); gap('LINE_side',4,"InNetClass('LINE')",'All',.5)
        gap('Pour',5,'InPolygon','All',.2); gap('Clearance',6,'All','All',.11); continue
    if nm=='Width': t=edit(t,MAXLIMIT=mm(5),MINLIMIT=mm(.13),PREFEREDWIDTH=mm(.13)); w=t; out.append((lead,edit(t,NAME='Width_LINE',PRIORITY=1,SCOPE1EXPRESSION="InNetClass('LINE')",PREFEREDWIDTH=mm(.5),UNIQUEID=uid('ruleWL')))); t=edit(t,PRIORITY=2)
    if nm=='RoutingVias': t=edit(t,HOLEWIDTH=mm(.3),WIDTH=mm(.5),MINHOLEWIDTH=mm(.2),MINWIDTH=mm(.45),MAXHOLEWIDTH=mm(.5),MAXWIDTH=mm(1))
    if nm=='ShortCircuit': out.append((lead,edit(t,NAME='Antenna_short_allowed',PRIORITY=1,SCOPE1EXPRESSION="InComponent('AE1')",SCOPE2EXPRESSION="InNet('RF_ANT') OR InNet('GND')",ALLOWED='TRUE',UNIQUEID=uid('ruleSC')))); t=edit(t,PRIORITY=2)
    if nm=='PlaneClearance': t=edit(t,CLEARANCE=mm(.2))
    if nm=='HoleToHoleClearance': t=edit(t,GAP=mm(.2))
    if nm=='MinimumSolderMaskSliver': t=edit(t,MINSOLDERMASKWIDTH=mm(.05))
    if nm=='SilkToSolderMaskClearance': t=edit(t,MINSILKSCREENTOMASKGAP='0mil')
    if nm=='SilkToSilkClearance': t=edit(t,SILKTOSILKCLEARANCE='0mil')
    if nm=='ComponentClearance': t=edit(t,GAP=mm(.05),VERTICALGAP='0mil')
    if nm=='PolygonConnect':
        t=edit(t,RELIEFCONDUCTORWIDTH=mm(.3),AIRGAPWIDTH=mm(.2)); out.append((lead,edit(t,NAME='PolygonConnect_direct',PRIORITY=1,SCOPE1EXPRESSION="InComponent('U1') OR InComponent('Q1') OR IsVia",CONNECTSTYLE='Direct',UNIQUEID=uid('rulePC')))); t=edit(t,PRIORITY=2)
    out.append((lead,t))
store('Rules6',[a+ole.block(t.encode('latin1')+b'\0') for a,t in out])
for k,n in(('Pads','Pads6'),('Vias','Vias6'),('Tracks','Tracks6'),('Arcs','Arcs6'),('Texts','Texts6'),('Fills','Fills6'),('Regions','Regions6'),('Shape','ShapeBasedRegions6')): store(n,rec[k])
S['WideStrings6/Header']=struct.pack('<I',len(wide)); S['WideStrings6/Data']=b''.join(struct.pack('<II',i,2*len(s)+2)+s.encode('utf-16le')+b'\0\0' for i,s in enumerate(wide))
store('UniqueIDPrimitiveInformation',[ole.block(par([('PRIMITIVEINDEX',i),('PRIMITIVEOBJECTID','Pad'),('UNIQUEID',uid(f'pad{i}'))])) for i in range(len(rec['Pads']))])
ole.write(os.path.join(OUT,NAME+'.PcbDoc'),S)
print({k:len(v) for k,v in rec.items()},'nets',len(nets),'parts',len(comps),'pours',len(polys)); print('names hidden on silkscreen (no room):',' '.join(hidden))
