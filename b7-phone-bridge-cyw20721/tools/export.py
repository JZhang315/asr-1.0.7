"""Gerbers, drill, placement, BOM, PDFs (run in parallel)."""
import subprocess,csv,os,zipfile,glob
from concurrent.futures import ThreadPoolExecutor
from design import *
R=os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)),'..')); KD=os.environ.get('B7_OUT') or R+'/kicad'; B=f'{KD}/{NAME}.kicad_pcb'; S=f'{KD}/{NAME}.kicad_sch'; M=f'{R}/manufacturing'; os.makedirs(M+'/gerber',exist_ok=True)
k=lambda *a:subprocess.run(['kicad-cli',*a],check=True,capture_output=True)
import tempfile; TD=tempfile.mkdtemp(); ed=',Edge.Cuts'
J=[('pcb','export','gerbers','-l','F.Cu,B.Cu,F.Paste,F.SilkS,B.SilkS,F.Mask,B.Mask,Edge.Cuts','--subtract-soldermask','-o',M+'/gerber/',B),('pcb','export','drill','-o',M+'/gerber/',B),
('pcb','export','pos','--format','csv','--units','mm','--side','front','-o',M+'/placement.csv',B),('sch','export','pdf','-o',R+'/schematic.pdf',S),
('pcb','export','pdf','-l','F.Cu,F.Mask,F.SilkS'+ed,'-o',TD+'/top.pdf',B),('pcb','export','pdf','-l','B.Cu,B.SilkS'+ed,'-o',TD+'/bot.pdf',B),('pcb','export','pdf','-l','F.Fab,F.SilkS,F.Mask'+ed,'-o',R+'/assembly-top.pdf',B)]
with ThreadPoolExecutor(4) as ex: list(ex.map(lambda a:k(*a),J))
g={}
for p in P:
    if p['ref'] in('AE1','R30','C44','C45','C58','J4') or p['ref'].startswith('TP'): continue
    g.setdefault((p['val'],p['fp'].split(':')[1],p['desc'] if p['mpn'] else '',p['mpn']),[]).append(p['ref'])
with open(M+'/bom.csv','w',newline='') as f:
    w=csv.writer(f); w.writerow(['Comment','Designator','Footprint','Qty','Suggested part','Function'])
    for (v,fp,d,m),r in g.items(): w.writerow([v,','.join(r),fp,len(r),m,d])
with zipfile.ZipFile(M+'/gerber.zip','w',zipfile.ZIP_DEFLATED) as z:
    for x in sorted(glob.glob(M+'/gerber/*')): z.write(x,os.path.basename(x))
print('BOM lines',len(g),'parts',sum(map(len,g.values())),'gerber files',len(glob.glob(M+'/gerber/*')))
