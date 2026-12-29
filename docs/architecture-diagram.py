import html
W,H=1790,900
C={"ms":("#eef0f3","#8a93a3"),"our":("#dcebff","#2f6fd0"),"sony":("#e2f4e4","#3d9a4b"),"hw":("#3b4252","#3b4252"),"note":("#fff8e1","#d9a800")}
o=[]
def box(x,y,w,h,kind,lines,bold0=True,fs=13):
    f,s=C[kind]; tc="#ffffff" if kind=="hw" else "#1c2330"
    o.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="7" fill="{f}" stroke="{s}" stroke-width="1.6"/>')
    n=len(lines); lh=fs+4; y0=y+h/2-(n-1)*lh/2+fs*0.36
    for i,t in enumerate(lines):
        wt="700" if (i==0 and bold0) else "400"
        o.append(f'<text x="{x+w/2}" y="{y0+i*lh:.1f}" text-anchor="middle" font-size="{fs}" font-weight="{wt}" fill="{tc}">{html.escape(t)}</text>')
def frame(x,y,w,h,title,col):
    o.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="12" fill="none" stroke="{col}" stroke-width="2" stroke-dasharray="7 5"/>')
    o.append(f'<text x="{x+14}" y="{y+21}" font-size="14" font-weight="700" fill="{col}">{html.escape(title)}</text>')
def varrow(x,y1,y2,both=True):
    ms=' marker-start="url(#a)"' if both else ''
    o.append(f'<line x1="{x}" y1="{y1}" x2="{x}" y2="{y2}" stroke="#444c5c" stroke-width="1.8"{ms} marker-end="url(#a)"/>')
def harrow(x1,x2,y,both=True,dash=False):
    ms=' marker-start="url(#a)"' if both else ''
    d=' stroke-dasharray="6 4"' if dash else ''
    o.append(f'<line x1="{x1}" y1="{y}" x2="{x2}" y2="{y}" stroke="#444c5c" stroke-width="1.8"{d}{ms} marker-end="url(#a)"/>')
def text(x,y,t,fs=12,anchor="middle",wt="400",col="#333b4a",it=False):
    st=' font-style="italic"' if it else ''
    o.append(f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-size="{fs}" font-weight="{wt}" fill="{col}"{st}>{html.escape(t)}</text>')

o.append(f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" font-family="Helvetica, Arial, DejaVu Sans, sans-serif">')
o.append('<defs><marker id="a" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="#444c5c"/></marker></defs>')
o.append(f'<rect width="{W}" height="{H}" fill="#ffffff"/>')
text(40,42,"Windows NT 4.0 (MIPS) on the PlayStation 2: how the pieces talk",22,"start","700","#1c2330")

cols=[60,246,432,618,804]; cw=176
# EE
frame(40,70,960,800,"Emotion Engine (EE): main CPU, MIPS R5900, 32 MB RAM","#5b6578")
frame(50,100,940,250,"Windows NT 4.0","#8a93a3")
box(60,130,362,45,"ms",["Applications · Win32 · file systems"],False)
box(432,130,300,45,"ms",["ntoskrnl.exe","stock file, about 50 words patched in memory"],True,12)
box(742,130,238,45,"our",["halps2.dll (our HAL)","clock, IRQL, kernel patch"],True,12)
stock=[["win32k.sys","framebuf.dll"],["disk, CD-ROM, floppy class","scsiport.sys"],["kbdclass.sys","mouclass.sys"],["TCP/IP stack","ndis.sys"],["winmm.dll","mmdrv.dll"]]
ours=[["ps2vid.sys","video miniport"],["ps2disk.sys","SCSI miniport"],["ps2kbd.sys","keyboard + mouse port"],["ps2net.sys","NDIS miniport"],["ps2snd.sys + ps2mix.dll","wave out + mixer"]]
svc=[["shadow frame buffer","NT draws here"],["block service","disk, 2 CD-ROMs, floppy"],["input service","key queue, mouse state"],["network service","frame queues"],["sound service","PCM writes, volume"]]
for i,x in enumerate(cols):
    box(x,190,cw,60,"ms",stock[i],False,12)
    box(x,270,cw,65,"our",ours[i],True,12)
    varrow(x+cw/2,251,269)
    varrow(x+cw/2,336,364)
o.append('<rect x="60" y="365" width="920" height="30" rx="6" fill="#f3f6fb" stroke="#2f6fd0" stroke-width="1.2"/>')
text(520,385,"firmware service table (ARC vendor vector): plain function calls, no device interrupts, drivers poll every 10 ms",12,"middle","400","#1c2330")
o.append('<rect x="50" y="410" width="940" height="325" rx="12" fill="none" stroke="#2f6fd0" stroke-width="2" stroke-dasharray="7 5"/>')
text(246,721,"Resident ARC firmware (ours): stays in memory while NT runs",14,"start","700","#2f6fd0")
for i,x in enumerate(cols):
    box(x,445,cw,65,"our",svc[i],True,12)
    varrow(x+cw/2,396,444)
    if i: varrow(x+cw/2,511,529)
varrow(cols[0]+cw/2,511,529,False)
box(60,530,cw,70,"our",["frame uploader","every vblank: whole frame","as a texture + pointer sprite"],True,12)
box(246,530,734,70,"our",["SIF bridge client","own SIF + RPC code (the Sony EE kernel is gone once NT starts), one call at a time"],True,12)
box(246,620,234,70,"our",["exception vectors","virtual R4000 interrupt","controller"],True,12)
box(490,620,270,70,"our",["r59emu","trap-and-emulate: LL/SC, DMULT/DDIV,","double-precision FP"],True,12)
box(770,620,210,70,"our",["ARC boot services","for the stock SETUPLDR","and osloader"],True,12)
# EE hardware
box(60,760,cw,80,"hw",["GS","Graphics Synthesizer","video out (480p)"],True,12)
box(246,760,234,80,"hw",["R5900 CPU","no LL/SC, no double FP,","no software interrupts"],True,12)
box(490,760,240,80,"hw",["INTC, DMAC, timers","10 ms clock = EE timer 0"],True,12)
box(740,760,240,80,"hw",["SIF","DMA channels 5 and 6"],True,12)
varrow(148,601,759,False); text(158,655,"GIF packets",11,"start"); text(158,669,"(DMA)",11,"start")
varrow(860,601,619,False) if False else None

# IOP
ic=[1120,1275,1430,1585]; iw=145
frame(1100,410,650,460,"I/O Processor (IOP): MIPS R3000, 2 MB RAM, Sony kernel still running","#3d9a4b")
box(1120,445,610,155,"our",["ntbridge.irx (ours): RPC server on the IOP","disk and CD images on the stick, read as raw sectors · NVRAM and log files","input pusher: keyboard and mouse state every 4 ms","sound ring (64 KB) with format conversion · network frame relay"],True,12)
mods=[("sony",["usbmass_bd, bdm","FAT32 (ps2sdk)"]),("our",["nthid.irx (ours)","USB HID driver"]),("our",["ntnet.irx (ours)","+ netman, smap, dev9"]),("sony",["audsrv","freesd (ps2sdk)"])]
for i,x in enumerate(ic):
    box(x,620,iw,55,mods[i][0],mods[i][1],True,12)
    varrow(x+iw/2,601,619)
box(1120,690,300,34,"sony",["usbd.irx (ps2sdk + our hub fix)"],True,12)
varrow(ic[0]+iw/2,676,689); varrow(ic[1]+iw/2,676,689)
box(1120,760,300,80,"hw",["USB 1.1 port + hub","pendrive: disk image, ISO files, logs","keyboard + mouse receiver"],True,12)
box(1430,760,iw,80,"hw",["Ethernet","adapter"],True,12)
box(1585,760,iw,80,"hw",["SPU2","sound chip"],True,12)
varrow(1270,725,759); varrow(ic[2]+iw/2,676,759); varrow(ic[3]+iw/2,676,759)
# SIF link
harrow(981,1119,553); text(1050,545,"SIF RPC",12,"middle","700"); 
harrow(1119,981,577,False,True); text(1050,594,"input push",11); text(1050,607,"(DMA, no request)",10)

# legend and notes
o.append('<rect x="1100" y="70" width="650" height="310" rx="12" fill="#fafbfc" stroke="#c9ced8" stroke-width="1.2"/>')
text(1120,98,"Legend",14,"start","700","#1c2330")
leg=[("ms","Microsoft code, unmodified on CD and disk"),("our","Written for this port"),("sony","Sony kernel / ps2sdk modules, reused"),("hw","Hardware")]
for i,(k,t) in enumerate(leg):
    f,s=C[k]; y=112+i*28
    o.append(f'<rect x="1120" y="{y}" width="26" height="18" rx="4" fill="{f}" stroke="{s}" stroke-width="1.6"/>')
    text(1158,y+14,t,13,"start")
text(1120,250,"Design in three lines",14,"start","700","#1c2330")
notes=["Every device except video sits behind the IOP, so NT gets thin drivers that",
       "pass requests through the firmware to drivers that run on the IOP.",
       "Instructions the R5900 lacks trap into r59emu; all other code runs natively.",
       "Video: the GS has no CPU-visible frame buffer, so NT draws into RAM and the",
       "firmware uploads the picture 60 times per second."]
for i,t in enumerate(notes): text(1120,274+i*20,t,12.5,"start")
o.append('</svg>')
open("architecture.svg","w").write("\n".join(x for x in o if x))
