"""Finds positions for the free parts (design.py: free()) and writes placement.json. Usage: place.py [seconds] [seeds] [keep]"""
import pcbnew,os,sys,json,subprocess,tempfile
import design as d
from design import *
T=os.path.dirname(os.path.abspath(__file__)); F='/usr/share/kicad/footprints/'; L=T+'/../kicad/b7-local.pretty'
W={'GND':0,'+3V3':.15,'V12':1,'VC':.4,'+5V':.7,'VBAT':.8,'SYS':1.2,'BAT_N':1.2,'VA':.6}
for n in('RXP','RXN','DP','DN','FP','FN','RXO','VB','PROG','CHG_IN','RXF','MICP','MICN','CIDF','VLX','DREF','AREF','VCM'): W[n]=2
W['VMID']=1.4
for n in('BAT_SENSE',): W[n]=.5
for n in('KEY','LED','HOOK','CHG','RST_N','LOG_TX','BT_RXD','BT_TXD','BT_RTS','BT_CTS','USB_5V'): W[n]=.6
for n in('XI','XO'): W[n]=4
for n in('VRF',): W[n]=.8
PAIR=[('L1.1','U1.12',4),('C60.1','L1.2',3),('C60.1','U1.15',1),('C61.1','U1.13',3),('C62.1','U1.14',3),('C63.1','U1.17',2),('C64.1','U1.20',2),('C65.1','U1.25',2),('C66.1','U1.39',2),('C76.1','U1.10',.5),
('C72.1','U2.11',3),('C73.1','U2.3',2),('C74.1','U2.14',2),('C75.1','U2.15',2),('C77.1','U2.16',2),('C23.1','U5.8',2),('C55.1','U9.5',2),('C8.1','U2.18',1),('C78.1','U2.17',1),
('C47.1','U10.4',2),('C82.1','U11.1',3),('C83.1','U11.5',3),('C46.1','U8.3',3),('C46.2','U8.2',2),('C14.1','U10.3',1),('C21.1','R32.2',2),('C26.1','R12.2',2)]
tf=tempfile.mkdtemp()+'/e.kicad_pcb'; pcbnew.SaveBoard(tf,pcbnew.CreateEmptyBoard()); b=pcbnew.LoadBoard(tf); nets=sorted({n for p in P for n in p['nets'].values()}); ix={n:i for i,n in enumerate(nets)}; ref={}
KEEP=[(0,0,22.7,7.75),(0,18.2,3.6,34.6),(10.2,9,15.1,16.9),(11.5,6.4,15.7,9.6),(22.6,0,32,3.4),(8.9,8.6,10.9,12.0),(4.9,12.6,5.9,13.8),(12.9,23.1+UP,20.9,ISO[0])]
lim=float(sys.argv[1]) if len(sys.argv)>1 else 20; seeds=int(sys.argv[2]) if len(sys.argv)>2 else 24
D=tempfile.mkdtemp(); o=[]; pads=[]; S=.0
for i,p in enumerate(P):
    l,n=p['fp'].split(':'); f=pcbnew.FootprintLoad(L if l=='local' else F+l+'.pretty',n); ref[p['ref']]=i
    b.Add(f); cy=[g.GetBoundingBox() for g in f.GraphicalItems() if g.GetLayer()==pcbnew.F_CrtYd]; c=cy[0] if cy else f.GetBoundingBox(False,False)
    for g in cy[1:]: c.Merge(g); q=[v/1e6 for v in(c.GetLeft(),c.GetTop(),c.GetRight(),c.GetBottom())]
    fr=p['ref'] in MOV; m={'U1':.9,'U2':.8,'U5':.35,'U8':.1,'U10':.1,'U11':.1,'R47':.45,'R48':.45,'C49':.35,'C50':.35}.get(p['ref'],float(os.environ.get('MARGIN','.06')))
    if p['ref'] in('AE1','J4'): q=[0,0,.01,.01]
    if p['ref'].startswith('TP'): q=[-1.02,-1.02,1.02,1.02]
    pl=[(ix.get(p['nets'].get(x.GetNumber()),-1),x.GetPosition().x/1e6,x.GetPosition().y/1e6,x.GetNumber()) for x in f.Pads()]; pads.append(pl)
    if fr or p['pcb'][1]<ISO[1]: S+=(q[2]-q[0]+2*m)*(q[3]-q[1]+2*m)
    if p['ref']=='R44': pass
    o.append(f"{int(fr)} {p['pcb'][0]} {p['pcb'][1]} {int(p['prot'])//90%4} {' '.join(map(str,q))} {m} {len(pl)} "+' '.join(f'{a} {x} {y}' for a,x,y,_ in pl))
print('area of parts %.0f mm2, room %.0f mm2'%(S,BW*(ISO[0]-.4)-22.7*6.6-0))
fi=lambda s:(ref[s.split('.')[0]],next(i for i,q in enumerate(pads[ref[s.split('.')[0]]]) if q[3]==s.split('.')[1]))
with open(D+'/in.txt','w') as f:
    f.write(f"{len(P)} {len(nets)} .35 .35 {BW-.35} {ISO[0]-.5}\n"+' '.join(str(W.get(n,1)) for n in nets)+'\n'+'\n'.join(o)+f'\n{len(KEEP)}\n'+'\n'.join(' '.join(map(str,k)) for k in KEEP)+f'\n{len(PAIR)}\n')
    for a,z,w in PAIR: f.write('%d %d %d %d %g\n'%(*fi(a),*fi(z),w))
    f.write(f"{ref['U1']} {len(FLEX)}\n"+'\n'.join(f"{fi(f'U1.{k}')[1]} {len(v)} "+' '.join(str(ix.get(n,-1)) for n in v) for k,v in FLEX.items())+'\n')
subprocess.run(['g++','-O3','-march=native','-std=c++17','-w','-o',D+'/pl',T+'/place.cpp'],check=True)
ps=[(s,subprocess.Popen([D+'/pl',D+'/in.txt',f'{D}/o{s}.txt',str(lim),str(s)])) for s in range(1,seeds+1)]
res=[]
for s,p in ps: p.wait(); a=list(map(float,open(f'{D}/o{s}.txt').readline().split())); res.append((round(a[0]*30+a[1]+a[2],1),s,a))
res.sort(); print(*res[:6],sep='\n')
keep=int(os.environ.get('KEEP','1'))
for k in range(keep):
    pl={}
    for ln in open(f'{D}/o{res[k][1]}.txt').readlines()[1:]:
        if ln[0]=='P': _,q,n=ln.split(); pl.setdefault('_U1',{})[pads[ref['U1']][int(q)][3]]=nets[int(n)] if int(n)>=0 else ''; continue
        i,x,y,r=ln.split(); pl[P[int(i)]['ref']]=(float(x),float(y),int(r))
    json.dump(pl,open(T+'/placement.json' if k==0 else f'{T}/placement{k}.json','w'),indent=0)
