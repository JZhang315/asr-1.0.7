"""picture of the placed (or routed) board: shot.py out.png [folder]"""
import pcbnew,sys,os
from design import *
from PIL import Image,ImageDraw,ImageFont
K=sys.argv[2] if len(sys.argv)>2 else os.path.dirname(os.path.abspath(__file__))+'/../kicad'; b=pcbnew.LoadBoard(f'{K}/{NAME}.kicad_pcb'); S=26
im=Image.new('RGB',(int(BW*S),int(BH*S)),'#101418'); d=ImageDraw.Draw(im,'RGBA'); f=ImageFont.load_default(size=11); q=lambda v:(v.x/1e6*S,v.y/1e6*S)
for t in b.GetTracks():
    if t.GetClass()=='PCB_TRACK': d.line([q(t.GetStart()),q(t.GetEnd())],fill=(220,70,70,170) if t.GetLayer()==0 else (70,110,230,150),width=max(1,int(t.GetWidth()/1e6*S)))
    else: x,y=q(t.GetPosition()); r=t.GetWidth()/2e6*S; d.ellipse((x-r,y-r,x+r,y+r),fill='#9a9a50')
for fp in b.GetFootprints():
    for p in fp.Pads():
        bb=p.GetBoundingBox(); d.rectangle([bb.GetLeft()/1e6*S,bb.GetTop()/1e6*S,bb.GetRight()/1e6*S,bb.GetBottom()/1e6*S],fill=(90,90,90) if p.GetNetname()=='GND' else (200,150,60))
    x,y=q(fp.GetPosition()); d.text((x,y),fp.GetReference(),fill='#7fffd4',font=f,anchor='mm')
im.save(sys.argv[1])
