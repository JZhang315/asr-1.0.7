"""Board map with dimensions, drawn from the real KiCad board."""
import pcbnew,os,sys
from diagrams import *
b=pcbnew.LoadBoard(os.path.join(T,'..','..','kicad','b7-phone-bridge-cyw20721.kicad_pcb')); K=16; OX,OY=360,50; BW,BH=32,59; G0,G1=35,39
d=S(1240,1080,'Board map: top view with sizes'); X=lambda v:OX+v*K; Y=lambda v:OY+v*K
d.rect(X(0),Y(0),BW*K,G0*K,SAFEL,SAFEL,0,0); d.rect(X(0),Y(G1),BW*K,(BH-G1)*K,LINEL,LINEL,0,0); d.rect(X(0),Y(0),16*K,7.1*K,BTL,BTL,0,0); d.a(f'<rect x="{X(0)}" y="{Y(G0)}" width="{BW*K}" height="{(G1-G0)*K}" fill="#FFFFFF" stroke="{INK}" stroke-width="1.5" stroke-dasharray="7 5"/>')
name={'J1','J2','J4','U1','U2','U4','U5','U6','U7','U8','U9','U10','U11','K1','D1','BT1','J3','C49','C50','D6','D7','Q2','BR1','Q1','RT1','SW1','D4','Y1','C1','R1','C5','C4','R6','L1','R47','R48'}
for f in b.GetFootprints():
    r=f.GetReference()
    if r=='AE1': continue
    c=f.GetCourtyard(pcbnew.F_CrtYd).BBox(); x,y,x2,y2=(v/1e6 for v in(c.GetLeft(),c.GetTop(),c.GetRight(),c.GetBottom())); x,x2=max(x,0),min(x2,BW); y2=min(y2,BH); w,h=x2-x,y2-y; m=.15; line=y>G1-.5
    d.a(f'<rect x="{X(x+m):.1f}" y="{Y(y+m):.1f}" width="{(w-2*m)*K:.1f}" height="{(h-2*m)*K:.1f}" rx="3" fill="#FFFFFF" stroke="{LINE if line else INK if r in("K1","U4","U6","U7","C49","C50") else SAFE}" stroke-width="1.8"/>')
    if r in name: s=min(19,(w-2*m)*K/len(r)*1.45,(h-2*m)*K*.75); d.text(X(x+w/2),Y(y+h/2)+s*.35,r,round(s,1),INK,True)
d.rect(X(0),Y(0),BW*K,BH*K,'none',INK,3,2); d.text(X(8),Y(3.4)+6,'antenna area: keep free',18,BT,True)
def dim(x1,y1,x2,y2,t,tx,ty,a='middle'): d.arrow((x1,y1),(x2,y2),col=MUT,both=True,sw=1.6); d.text(tx,ty,t,19,INK,True,a)
dim(X(0),Y(BH)+24,X(BW),Y(BH)+24,'32 mm',X(16),Y(BH)+50); dim(X(BW)+24,Y(0),X(BW)+24,Y(BH),'59 mm',X(BW)+36,Y(24),'start')
L=lambda x,y,tx,ty,t,s,c,an='end': (d.ln((tx+(8 if an=='end' else -8),ty-6),(x,y),col=c,sw=1.6),d.text(tx,ty,t,20,c,True,an),d.text(tx,ty+22,s,16,MUT,False,an))
L(X(1.8),Y(8.9),300,Y(6.2),'SW1','button',SAFE); L(X(2),Y(11.6),300,Y(9.8),'D4','light',SAFE); L(X(.3),Y(15.5),300,Y(14.3),'BT1','battery socket,\nplus is on the left',SAFE); L(X(.3),Y(26),300,Y(23),'J4','programming cable,\npin 1 (GND) at the top',SAFE); L(X(3.8),Y(37),300,Y(35),'K1, U4, C49, C50,','U6, U7: cross the barrier,\n4.2 mm gap below them',INK); L(X(.6),Y(52),300,Y(51),'J1','RJ11, telephone line',LINE)
q=X(BW)+100
L(X(10.4),Y(9),q,Y(2),'J3','antenna connector',BT,'start'); L(X(31.8),Y(8.6),q,Y(7),'J2','USB-C: 5 V, charging',SAFE,'start'); L(X(16.5),Y(17.5),q,Y(13),'U1','Bluetooth chip',SAFE,'start'); L(X(22.7),Y(21),q,Y(18),'U2','voice converter',SAFE,'start'); L(X(31.3),Y(44),q,Y(43),'RT1, D1','fuse and surge\nprotection',LINE,'start'); L(X(30.6),Y(55),q,Y(54),'Q1','gets warm',LINE,'start')
d.save('08-board-map')
