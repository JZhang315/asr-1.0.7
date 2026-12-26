"""Compare the netlist KiCad extracts from the drawn schematic with the design table."""
import re,sys,subprocess,os
from design import *
K=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad')
subprocess.run(['kicad-cli','sch','export','netlist','-o',K+'/netlist.net',f'{K}/{NAME}.kicad_sch'],check=True,capture_output=True)
t=open(K+'/netlist.net').read(); got={}
for blk in re.split(r'\(net \(code',t)[1:]:
    n=re.search(r'\(name "([^"]*)"',blk)[1]
    for r,p in re.findall(r'\(node \(ref "([^"]*)"\) \(pin "([^"]*)"',blk): got[(r,p)]=n
want={(p['ref'],k):v for p in P for k,v in p['nets'].items()}
bad=[(k,v,got.get(k)) for k,v in want.items() if got.get(k)!=v]
extra=[(k,v) for k,v in got.items() if k not in want and not v.startswith('unconnected')]
cnt={}
for k,v in want.items(): cnt.setdefault(v,set()).add(k[0])
single=[n for n,s in cnt.items() if len(s)<2]
print(f'pins checked {len(want)}  nets {len(cnt)}  mismatches {len(bad)}  extra {len(extra)}  single-part nets {single}')
for b in bad[:30]+extra[:20]: print('  ',b)
sys.exit(bool(bad or extra or single))
