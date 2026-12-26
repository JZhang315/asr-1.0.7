#!/usr/bin/env python3
"""Tests flash.sh without a board: plays the chip on a pseudo terminal, answers the commands of the writing program and compares
every byte that it writes.   sudo tests/flash.py [debug]      Needs root: the writing program accepts only names like /dev/tty...,
so the pseudo terminal gets such a name in a private view of /dev that nobody else sees. No real serial port is touched."""
import os,pty,tty,sys,select,struct,zlib,subprocess,time,tempfile
os.chdir(os.path.dirname(os.path.abspath(__file__))+'/..')
if os.geteuid(): sys.exit('needs root')
D=tempfile.mkdtemp(); NAME='/dev/ttyS31'
m,s=pty.openpty(); tty.setraw(m); tty.setraw(s); port=os.ttyname(s)
p=subprocess.Popen(['unshare','-m','bash','-c','mount --bind '+port+' '+NAME+' && exec ./flash.sh '+' '.join(sys.argv[1:])+' '+NAME],stdin=subprocess.PIPE,stdout=open(D+'/out.txt','w'),stderr=subprocess.STDOUT); time.sleep(.5); p.stdin.write(b'\n'); p.stdin.close()
buf=b''; mem={}; ops={}; t0=time.time(); log=[]
while p.poll() is None and time.time()-t0<60:
    if not select.select([m],[],[],.2)[0]: continue
    buf+=os.read(m,4096)
    while len(buf)>=4 and len(buf)>=4+buf[3]:
        if buf[0]!=1: log.append('strange byte %02x'%buf[0]); buf=buf[1:]; continue
        op=struct.unpack('<H',buf[1:3])[0]; a=buf[4:4+buf[3]]; buf=buf[4+buf[3]:]; ops[op]=ops.get(op,0)+1; r=b''
        if len(log)<12: log.append('%04X %s'%(op,a[:12].hex()))
        if op==0xFC4C:
            ad=struct.unpack('<I',a[:4])[0]
            for i,b in enumerate(a[4:]): mem[ad+i]=b
        if op==0xFCCC:
            ad,n=struct.unpack('<II',a[:8]); r=struct.pack('<I',zlib.crc32(bytes(mem.get(ad+i,255) for i in range(n)))); log.append('crc %08x %d'%(ad,n))
        os.write(m,bytes([4,14,4+len(r),1,op&255,op>>8,0])+r)
def hexf(f):
    d={}; base=0
    for l in open(f):
        b=bytes.fromhex(l.strip()[1:]); n,ad,t=b[0],b[1]<<8|b[2],b[3]
        if t==4: base=(b[4]<<8|b[5])<<16
        if t==2: base=(b[4]<<8|b[5])<<4
        if t==0:
            for i in range(n): d[base+ad+i]=b[4+i]
    return d
def right(d): return sum(mem.get(k)==v for k,v in d.items())
want=hexf('build/debug/b7_download.hex' if 'debug' in sys.argv else 'release/b7.hex'); mini=hexf('release/minidriver.hex')
ok=p.poll()==0 and right(want)==len(want) and right(mini)==len(mini) and not any('strange' in l for l in log)
print(f"{'ok  ' if ok else 'FAIL'}  program {right(want)} of {len(want)} bytes right, helper {right(mini)} of {len(mini)}, check sums asked: {ops.get(0xFCCC,0)}")
if not ok: print(open(D+'/out.txt').read()); p.poll() is None and p.kill()
sys.exit(not ok)
