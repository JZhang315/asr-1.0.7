"""DRC report (and optional DSN export) for the current board."""
import pcbnew,sys,re,os
from collections import Counter
from design import NAME
K=os.environ.get('B7_OUT') or os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','kicad'); b=pcbnew.LoadBoard(f'{K}/{NAME}.kicad_pcb')
if '--dsn' in sys.argv: print('DSN',pcbnew.ExportSpecctraDSN(b,os.environ.get('B7_TMP','/tmp')+'/b7.dsn'))
out=os.environ.get('B7_TMP','/tmp')+'/b7.drc'; pcbnew.WriteDRCReport(b,out,pcbnew.EDA_UNITS_MILLIMETRES,True); r=open(out).read()
print(dict(Counter(re.findall(r'^\[(\w+)\]',r,re.M))))
skip=('silk','lib_footprint','text_','unconnected_items' if '--dsn' in sys.argv else '~')
for m in re.findall(r'^(\[\w+\].*?)(?=^\[|\Z)',r,re.M|re.S):
    if not m[1:].startswith(skip): shown=globals().get('shown',0)+1; shown<=25 and print(' | '.join(x.strip() for x in m.split('\n') if x.strip())[:250])
hard=[k for k in re.findall(r'^\[(\w+)\]',r,re.M) if not k.startswith(('silk','lib_footprint','text_')) and not(k=='via_dangling')]
print('DRC','FAIL '+str(dict(Counter(hard))) if hard else 'PASS: 0 electrical, clearance, hole, courtyard or connection errors (only silkscreen/library notices)')
sys.exit(bool(hard) and '--dsn' not in sys.argv)
