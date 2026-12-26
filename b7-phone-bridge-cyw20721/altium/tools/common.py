import os,sys,hashlib
T=os.path.dirname(os.path.abspath(__file__)); OUT=os.path.join(T,'..'); sys.path.insert(0,os.path.join(T,'..','..','tools'))
from design import P,BW,BH,ISO,ANT,GNDPOLY
NAME='B7-Phone-Bridge-CYW20721'
PART={p['ref']:p for p in P}
def uid(seed):          # Altium style 8-letter id, always the same for the same object
    h=hashlib.sha256(('b7'+seed).encode()).digest(); return ''.join(chr(65+b%25) for b in h[:8])
def cp(s): return s.encode('cp1252','replace')
def par(pairs): return cp(''.join(f'|{k}={v}' for k,v in pairs))+b'\0'
