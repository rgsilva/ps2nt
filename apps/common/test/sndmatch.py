#!/usr/bin/env python3
"""Finds a game's sound effects in a PS2SNDCAP capture (the PCM that ntbridge gave to audsrv).

  sndmatch.py CAP doom|quake|wolf|duke [START SECONDS [THRESHOLD]]

Reads the effects from the game data in apps/*/ (wad, id1, data), converts them to 22050 Hz as the mixer
and ntbridge do, and looks for them with a normalized correlation (1.000 = the same samples up to
the volume). Prints time in the capture (silence is not in it), name, correlation, left and right
gain, length used. Needs numpy and scipy."""
import os
import sys, struct, numpy as np
from scipy.signal import fftconvolve
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '')
def doom():
    d=open(R+'apps/doom/wad/doom1.wad','rb').read()
    n,o=struct.unpack('<II',d[4:12]); out={}
    for i in range(n):
        p,s,nm=struct.unpack('<II8s',d[o+16*i:o+16*i+16]); nm=nm.rstrip(b'\0').decode()
        if nm.startswith('DS'):
            f,r,l=struct.unpack('<HHI',d[p:p+8])
            x=np.frombuffer(d[p+24:p+8+l-16],np.uint8).astype(float)-128
            out[nm]=np.repeat(x,2)*256 if r==11025 else x*256
    return out
def quake():
    d=open(R+'apps/quake/id1/pak0.pak','rb').read()
    o,l=struct.unpack('<II',d[4:12]); out={}
    for i in range(l//64):
        nm,p,s=struct.unpack('<56sII',d[o+64*i:o+64*i+64]); nm=nm.split(b'\0')[0].decode()
        if nm.endswith('.wav'):
            w=d[p:p+s]; k=w.find(b'data'); n=struct.unpack('<I',w[k+4:k+8])[0]
            rate=struct.unpack('<I',w[24:28])[0]; bits=struct.unpack('<H',w[34:36])[0]
            x=(np.frombuffer(w[k+8:k+8+n],np.uint8).astype(float)-128)*256 if bits==8 else np.frombuffer(w[k+8:k+8+n//2*2],'<i2').astype(float)
            if rate==11025: out[nm[6:]]=np.repeat(x,2)
    return out
def interp(x,rate):
    t=np.arange(int((len(x)-1)*22050/rate))*rate/22050
    return np.interp(t,np.arange(len(x)),x)
def wolf():
    d=open(R+'apps/wolf3d/data/vswap.wl1','rb').read()
    n,spr,snd=struct.unpack('<HHH',d[:6]); off=struct.unpack('<%dI'%n,d[6:6+4*n]); ln=struct.unpack('<%dH'%n,d[6+4*n:6+6*n])
    info=struct.unpack('<%dH'%(ln[n-1]//2),d[off[n-1]:off[n-1]+ln[n-1]//2*2]); out={}
    for i in range(len(info)//2):
        a,l=info[2*i],info[2*i+1]
        if a+snd>=n-1: break
        x=np.frombuffer(d[off[snd+a]:off[snd+a]+l],np.uint8).astype(float)-128
        if len(x)>200: out['digi%02d'%i]=interp(x*256,7042)
    return out
def duke():
    d=open(R+'apps/duke3d/data/DUKE3D.GRP','rb').read(); n=struct.unpack('<I',d[12:16])[0]; p=16+16*n; out={}
    for i in range(n):
        nm=d[16+16*i:28+16*i].rstrip(b'\0').decode(); s=struct.unpack('<I',d[28+16*i:32+16*i])[0]
        if nm.upper().endswith('.VOC'):
            v=d[p:p+s]; q=struct.unpack('<H',v[20:22])[0]
            if v[q]==1:
                l=v[q+1]|v[q+2]<<8|v[q+3]<<16; rate=1000000/(256-v[q+4]); x=np.frombuffer(v[q+6:q+4+l],np.uint8).astype(float)-128
            elif v[q]==9:
                l=v[q+1]|v[q+2]<<8|v[q+3]<<16; rate=struct.unpack('<I',v[q+4:q+8])[0]; x=np.frombuffer(v[q+16:q+4+l],np.uint8).astype(float)-128
            else: x=None
            if x is not None and len(x)>200: out[nm]=interp(x*256,rate)
        p+=s
    return out
cap=np.fromfile(sys.argv[1],'<i2').reshape(-1,2).astype(float)
fx = {"doom": doom, "quake": quake, "wolf": wolf, "duke": duke}[sys.argv[2]]()
t0=float(sys.argv[3]) if len(sys.argv)>3 else 0
thr=float(sys.argv[4]) if len(sys.argv)>4 else 0.7
cap=cap[int(t0*22050):]
print('capture %.1f s from %.1f, %d effects, peak L %d R %d'%(len(cap)/22050,t0,len(fx),abs(cap[:,0]).max(),abs(cap[:,1]).max()))
m=cap.sum(1)/2; e2=np.concatenate([[0],np.cumsum(m*m)]); hits=[]
for nm,x in fx.items():
    x=x-0; L=min(len(x),22050); x=x[:L]; ex=(x*x).sum()
    if ex==0 or L>len(m): continue
    c=fftconvolve(m,x[::-1],'valid'); e=e2[L:]-e2[:-L]; ncc=c/np.sqrt(np.maximum(e,1e3*L)*ex)
    while True:
        k=int(ncc.argmax())
        if ncc[k]<thr: break
        s=cap[k:k+L]; hits.append((t0+k/22050,nm,ncc[k],(s[:,0]*x).sum()/ex,(s[:,1]*x).sum()/ex,L/22050))
        ncc[max(0,k-L//2):k+L//2+1]=0
hits=sorted(h for h in hits if max(h[3],h[4])>0.02); best=[]  # not the silence of other programs
for h in hits:
    if best and abs(h[0]-best[-1][0])<0.01 and h[2]<best[-1][2]: continue
    best.append(h)
for h in best: print('%8.3f s  %-24s ncc %.3f gain L %.3f R %.3f  (%.2f s)'%h)
