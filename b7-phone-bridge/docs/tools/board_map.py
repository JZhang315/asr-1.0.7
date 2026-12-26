"""Board map with dimensions, drawn from the real KiCad board."""
import pcbnew,os,sys
from diagrams import *
b=pcbnew.LoadBoard(os.path.join(T,'..','..','kicad','b7-phone-bridge.kicad_pcb')); K=17; OX,OY=360,70; BW,BH=32,50
d=S(1240,1010,'Board map: top view with sizes'); X=lambda v:OX+v*K; Y=lambda v:OY+v*K
d.rect(X(0),Y(0),BW*K,BH*K,BG,INK,3,2); d.rect(X(0),Y(30)+0,BW*K,(BH-30)*K,LINEL,LINEL,0,0); d.rect(X(0),Y(0),BW*K,26*K,SAFEL,SAFEL,0,0); d.rect(X(0),Y(0),22.6*K,6.45*K,BTL,BTL,0,0); d.a(f'<rect x="{X(0)}" y="{Y(26)}" width="{BW*K}" height="{4*K}" fill="#FFFFFF" stroke="{INK}" stroke-width="1.5" stroke-dasharray="7 5"/>')
name={'J1','J2','U1','U4','U5','U6','U7','K1','D1','BT1','U8','J3','R45','R46','C48','C49','C50','U9','D6','BR1','Q1','RT1','SW1','D4','Y1','C14','C1','R1','C5','C4','R6'}
for f in b.GetFootprints():
    r=f.GetReference()
    if r=='AE1': continue
    c=f.GetCourtyard(pcbnew.F_CrtYd).BBox(); x,y,w,h=(v/1e6 for v in(c.GetLeft(),c.GetTop(),c.GetWidth(),c.GetHeight())); m=.18; w=min(w,BW-x+.0) ; line=y>29 
    d.a(f'<rect x="{X(x+m):.1f}" y="{Y(y+m):.1f}" width="{(w-2*m)*K:.1f}" height="{(h-2*m)*K:.1f}" rx="3" fill="#FFFFFF" stroke="{LINE if line else INK if r in("K1","U4","U6","U7","C49","C50") else SAFE}" stroke-width="1.8"/>')
    if r in name: s=min(19,(w-2*m)*K/len(r)*1.45,(h-2*m)*K*.75); d.text(X(x+w/2),Y(y+h/2)+s*.35,r,round(s,1),INK,True)
for k,v in((1,1),): pass
d.rect(X(0),Y(0),BW*K,BH*K,'none',INK,3,2); d.text(X(11.3),Y(3.4)+6,'antenna area: keep free',19,BT,True); d.text(X(16),Y(25)+6,'',18)
def dim(x1,y1,x2,y2,t,tx,ty,a='middle'): d.arrow((x1,y1),(x2,y2),col=MUT,both=True,sw=1.6); d.text(tx,ty,t,19,INK,True,a)
dim(X(0),Y(BH)+28,X(BW),Y(BH)+28,'32 mm',X(16),Y(BH)+56); dim(X(BW)+28,Y(0),X(BW)+28,Y(BH),'50 mm',X(BW)+42,Y(24),'start')
L=lambda x,y,tx,ty,t,s,c,an='end': (d.ln((tx+(8 if an=='end' else -8),ty-6),(x,y),col=c,sw=1.6),d.text(tx,ty,t,20,c,True,an),d.text(tx,ty+23,s,16,MUT,False,an))
L(X(2.4),Y(8.9),300,Y(8.2),'SW1','button',SAFE); L(X(2),Y(11.35),300,Y(11.4),'D4','light',SAFE); L(X(10.2),Y(9),X(BW)+90,Y(3.4),'J3','antenna connector',BT,'start'); L(X(.7),Y(16),300,Y(15),'BT1','battery socket,\nplus is on the left',SAFE); L(X(7.4),Y(19.2),300,Y(20),'U8','battery protection',SAFE); L(X(2.6),Y(28),300,Y(27.5),'K1, U4, C49, C50,','U6, U7: cross the barrier,\n4.3 mm gap below them',INK); L(X(2.5),Y(43),300,Y(41),'J1','RJ11, telephone line',LINE)
L(X(31.5),Y(8.6),X(BW)+90,Y(8),'J2','USB-C: charging and\nprogramming',SAFE,'start'); L(X(31),Y(35.3),X(BW)+90,Y(36),'RT1, D1','fuse and surge\nprotection',LINE,'start'); L(X(31),Y(46),X(BW)+90,Y(45),'Q1','gets warm',LINE,'start')
d.save('08-board-map')
