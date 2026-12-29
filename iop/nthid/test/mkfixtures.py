#!/usr/bin/env python3
# Writes fixtures.h:  python3 -I mkfixtures.py fixtures.h
# generates iop/nthid/test/fixtures.h: descriptor sets written from public knowledge (lsusb -v /
# usbhid-dump listings seen in forums and kernel bug reports), NOT dumps of the user's devices.
import sys
def h(s): return [int(x,16) for x in s.split()]
def dev(vid,pid,bcd,mfr,prod,usb=0x200,cls=0,mps0=8):
    return [18,1,usb&255,usb>>8,cls,0,0,mps0,vid&255,vid>>8,pid&255,pid>>8,bcd&255,bcd>>8,mfr,prod,0,1]
def cfg(ifaces,attr=0xa0,power=49):
    body=[]
    for (num,c,s,p,rd,eps) in ifaces:
        body+= [9,4,num,0,len(eps),c,s,p,0]
        if rd is not None: body+=[9,0x21,0x11,0x01,0,1,0x22,len(rd)&255,len(rd)>>8]
        for (addr,mps,iv) in eps: body+=[7,5,addr,3,mps&255,mps>>8,iv]
    tot=9+len(body)
    return [9,2,tot&255,tot>>8,len(ifaces),1,0,attr,power]+body
S={}
# Logitech keyboard interface (Unifying/Nano/Bolt receivers, interface 0)
LOGI_KBD=h("05 01 09 06 a1 01 05 07 19 e0 29 e7 15 00 25 01 75 01 95 08 81 02 81 03 95 05 05 08 19 01 29 05 91 02 95 01 75 03 91 01 95 06 75 08 15 00 26 ff 00 05 07 19 00 2a ff 00 81 00 c0")
# Unifying interface 1: mouse (ID 2, 16 buttons, 12-bit X/Y, wheel, AC pan), consumer (ID 3), system (ID 4), vendor (ID 8)
UNI_MOUSE=h("""05 01 09 02 a1 01 85 02 09 01 a1 00 05 09 19 01 29 10 15 00 25 01 95 10 75 01 81 02
05 01 16 01 f8 26 ff 07 75 0c 95 02 09 30 09 31 81 06 15 81 25 7f 75 08 95 01 09 38 81 06
05 0c 0a 38 02 95 01 81 06 c0 c0
05 0c 09 01 a1 01 85 03 75 10 95 02 15 01 26 ff 02 19 01 2a ff 02 81 00 c0
05 01 09 80 a1 01 85 04 75 02 95 01 15 01 25 03 09 82 09 81 09 83 81 60 75 06 81 03 c0
06 bc ff 09 88 a1 01 85 08 19 01 29 ff 15 01 26 ff 00 75 08 95 01 81 00 c0""")
UNI_HIDPP=h("""06 00 ff 09 01 a1 01 85 10 75 08 95 06 15 00 26 ff 00 09 01 81 00 09 01 91 00 c0
06 00 ff 09 02 a1 01 85 11 75 08 95 13 15 00 26 ff 00 09 02 81 00 09 02 91 00 c0
06 00 ff 09 04 a1 01 85 20 75 08 95 0e 15 00 26 ff 00 09 41 81 00 09 41 91 00 85 21 95 1f 15 00 26 ff 00 09 42 81 00 09 42 91 00 c0""")
# the user's Unifying receiver, dumped by hidprobe on the console (probe/logs/console/run1.txt):
# keyboard usages up to 0xa4, mouse max packet 8; report descriptors of if1/if2 as above
UNI_KBD_REAL=h("05 01 09 06 a1 01 05 07 19 e0 29 e7 15 00 25 01 75 01 95 08 81 02 81 03 95 05 05 08 19 01 29 05 91 02 95 01 75 03 91 01 95 06 75 08 15 00 26 a4 00 05 07 19 00 2a a4 00 81 00 c0")
S['unifying']=dict(name="Logitech Unifying receiver 046d:c52b (console dump 2026-12-25)",
  dev=dev(0x046d,0xc52b,0x1203,1,2),
  cfg=cfg([(0,3,1,1,UNI_KBD_REAL,[(0x81,8,8)]),(1,3,1,2,UNI_MOUSE,[(0x82,8,2)]),(2,3,0,0,UNI_HIDPP,[(0x83,32,2)])],power=49),
  rd=[UNI_KBD_REAL,UNI_MOUSE,UNI_HIDPP])
# Bolt: mouse with 16-bit X/Y
BOLT_MOUSE=h("""05 01 09 02 a1 01 85 02 09 01 a1 00 05 09 19 01 29 10 15 00 25 01 95 10 75 01 81 02
05 01 16 01 80 26 ff 7f 75 10 95 02 09 30 09 31 81 06 15 81 25 7f 75 08 95 01 09 38 81 06
05 0c 0a 38 02 95 01 81 06 c0 c0
05 0c 09 01 a1 01 85 03 75 10 95 02 15 01 26 ff 02 19 01 2a ff 02 81 00 c0
05 01 09 80 a1 01 85 04 75 02 95 01 15 01 25 03 09 82 09 81 09 83 81 60 75 06 81 03 c0""")
S['bolt']=dict(name="Logitech Bolt receiver 046d:c548",
  dev=dev(0x046d,0xc548,0x0502,1,2),
  cfg=cfg([(0,3,1,1,LOGI_KBD,[(0x81,8,4)]),(1,3,1,2,BOLT_MOUSE,[(0x82,16,1)]),(2,3,0,0,UNI_HIDPP,[(0x83,64,1)])],power=49),
  rd=[LOGI_KBD,BOLT_MOUSE,UNI_HIDPP])
# Nano receiver (MK270 class): two interfaces, HID++ reports inside interface 1
NANO_MOUSE=UNI_MOUSE[:]+h("""06 00 ff 09 01 a1 01 85 10 75 08 95 06 15 00 26 ff 00 09 01 81 00 09 01 91 00 c0
06 00 ff 09 02 a1 01 85 11 75 08 95 13 15 00 26 ff 00 09 02 81 00 09 02 91 00 c0""")
S['nano']=dict(name="Logitech Nano receiver 046d:c534 (MK270 class)",
  dev=dev(0x046d,0xc534,0x2901,1,2,usb=0x110),
  cfg=cfg([(0,3,1,1,LOGI_KBD,[(0x81,8,10)]),(1,3,1,2,NANO_MOUSE,[(0x82,20,2)])],power=49),
  rd=[LOGI_KBD,NANO_MOUSE])
# plain boot keyboard (Dell KB212-B class)
PLAIN_KBD=h("05 01 09 06 a1 01 05 07 19 e0 29 e7 15 00 25 01 75 01 95 08 81 02 95 01 75 08 81 01 95 05 75 01 05 08 19 01 29 05 91 02 95 01 75 03 91 01 95 06 75 08 15 00 25 65 05 07 19 00 29 65 81 00 c0")
S['plainkbd']=dict(name="plain boot keyboard 413c:2107 (Dell KB212-B class)",
  dev=dev(0x413c,0x2107,0x0178,1,2,usb=0x110),
  cfg=cfg([(0,3,1,1,PLAIN_KBD,[(0x81,8,10)])],power=50),
  rd=[PLAIN_KBD])
# keyboard with media keys on interface 1 (Microsoft Wired Keyboard 600 class)
MS_MEDIA=h("""05 0c 09 01 a1 01 85 01 15 00 26 ff 03 19 00 2a ff 03 75 10 95 01 81 00 c0
05 01 09 80 a1 01 85 03 19 81 29 83 15 00 25 01 75 01 95 03 81 02 95 05 81 01 c0
06 00 ff 09 01 a1 01 85 07 15 00 26 ff 00 75 08 95 07 09 01 81 02 c0""")
S['mskbd']=dict(name="keyboard + media interface 045e:0750 (Microsoft Wired Keyboard 600 class)",
  dev=dev(0x045e,0x0750,0x0110,1,2,usb=0x110),
  cfg=cfg([(0,3,1,1,PLAIN_KBD,[(0x81,8,10)]),(1,3,0,0,MS_MEDIA,[(0x82,8,10)])],power=50),
  rd=[PLAIN_KBD,MS_MEDIA])
# NKRO gaming keyboard: interface 1 is a bitmap of usages 0-0x77 (no boot protocol)
NKRO=h("05 01 09 06 a1 01 85 01 05 07 19 e0 29 e7 15 00 25 01 75 01 95 08 81 02 19 00 29 77 95 78 81 02 c0")
S['nkro']=dict(name="NKRO keyboard, bitmap interface (generic gaming keyboard class)",
  dev=dev(0x1234,0x5678,0x0100,1,2),
  cfg=cfg([(0,3,1,1,PLAIN_KBD,[(0x81,8,1)]),(1,3,0,0,NKRO,[(0x82,32,1)])],power=100),
  rd=[PLAIN_KBD,NKRO])
# plain 3-button wheel mouse (Microsoft Basic Optical / Pixart class)
PLAIN_MOUSE=h("05 01 09 02 a1 01 09 01 a1 00 05 09 19 01 29 03 15 00 25 01 95 03 75 01 81 02 95 01 75 05 81 03 05 01 09 30 09 31 09 38 15 81 25 7f 75 08 95 03 81 06 c0 c0")
S['plainmouse']=dict(name="plain wheel mouse 045e:0084 (Microsoft Basic Optical class)",
  dev=dev(0x045e,0x0084,0x0000,1,2,usb=0x110),
  cfg=cfg([(0,3,1,2,PLAIN_MOUSE,[(0x81,4,10)])],power=50),
  rd=[PLAIN_MOUSE])
# 5-button mouse with 16-bit X/Y and report ID 1 (gaming mouse class)
GAME_MOUSE=h("05 01 09 02 a1 01 85 01 09 01 a1 00 05 09 19 01 29 05 15 00 25 01 95 05 75 01 81 02 95 01 75 03 81 01 05 01 16 00 80 26 ff 7f 75 10 95 02 09 30 09 31 81 06 15 81 25 7f 75 08 95 01 09 38 81 06 c0 c0")
S['gamemouse']=dict(name="5-button mouse, 16-bit X/Y, report ID 1 (gaming mouse class)",
  dev=dev(0x1bcf,0x0005,0x0014,1,2),
  cfg=cfg([(0,3,1,2,GAME_MOUSE,[(0x81,8,1)])],power=100),
  rd=[GAME_MOUSE])
# PCSX2 v2.9.12 emulated devices: exact, from pcsx2/USB/usb-hid/usb-hid.cpp
PCSX2_KBD_RD=h("05 01 09 06 a1 01 05 07 19 e0 29 e7 15 00 25 01 75 01 95 08 81 02 75 08 95 01 81 01 05 07 19 00 29 ff 15 00 26 ff 00 75 08 95 06 81 00 05 08 19 01 29 05 15 00 25 01 75 01 95 05 91 02 75 03 95 01 91 01 c0")
PCSX2_MOUSE_RD=h("05 01 09 02 a1 01 09 01 a1 00 05 09 19 01 29 03 15 00 25 01 95 03 75 01 81 02 95 01 75 05 81 01 05 01 09 30 09 31 09 38 15 81 25 7f 75 08 95 03 81 06 c0 c0")
S['pcsx2kbd']=dict(name="PCSX2 hidkbd (exact)", exact=1,
  dev=[0x12,0x01,0x10,0x01,0,0,0,8,0x10,0x05,0x02,0x00,0x20,0x00,1,2,0,1],
  cfg=h("09 02 22 00 01 01 02 a0 14 09 04 00 00 01 03 01 01 00 09 21 10 01 0f 01 22 44 00 07 05 81 03 08 00 0a"),
  rd=[PCSX2_KBD_RD])
S['pcsx2mouse']=dict(name="PCSX2 hidmouse (exact)", exact=1,
  dev=[0x12,0x01,0x10,0x00,0,0,0,8,0x27,0x06,0x01,0x00,0,0,3,2,1,1],
  cfg=h("09 02 22 00 01 01 04 a0 32 09 04 00 00 01 03 01 02 05 09 21 01 00 00 01 22 34 00 07 05 81 03 04 00 0a"),
  rd=[PCSX2_MOUSE_RD])
assert len(PCSX2_KBD_RD)==0x44, len(PCSX2_KBD_RD)
assert len(PCSX2_MOUSE_RD)==52, len(PCSX2_MOUSE_RD)
out=["/* Descriptor sets for test/hidtest.c. Generated by a script; edit by hand when real dumps come.",
" * All sets except the PCSX2 ones are FROM MEMORY (public listings of these device classes), to be",
" * replaced by the real dumps from probe/hidprobe.elf (lines \"... config [hex]\" and \"... rdesc hex\"). */",""]
def arr(n,b):
    s="static const unsigned char %s[%d] = {"%(n,len(b))
    lines=[]
    for i in range(0,len(b),16): lines.append("\t"+", ".join("0x%02x"%x for x in b[i:i+16])+",")
    return s+"\n"+"\n".join(lines)+"\n};"
names=[]
for k,v in S.items():
    out.append("/* %s%s */"%(v['name'], "" if v.get('exact') else ": from memory, to be replaced by the real dump from hidprobe"))
    out.append(arr("%s_dev"%k,v['dev'])); out.append(arr("%s_cfg"%k,v['cfg']))
    for i,r in enumerate(v['rd']): out.append(arr("%s_rd%d"%(k,i),r))
    out.append("")
out.append("struct fixture { const char *key, *name; const unsigned char *dev, *cfg; int cfglen; int nrd; const unsigned char *rd[4]; int rdlen[4]; };")
out.append("static const struct fixture fixtures[] = {")
for k,v in S.items():
    rds=", ".join("%s_rd%d"%(k,i) for i in range(len(v['rd'])))
    lens=", ".join("sizeof(%s_rd%d)"%(k,i) for i in range(len(v['rd'])))
    out.append('\t{"%s", "%s", %s_dev, %s_cfg, sizeof(%s_cfg), %d, {%s}, {%s}},'%(k,v['name'],k,k,k,len(v['rd']),rds,lens))
out.append("};")
open(sys.argv[1],"w").write("\n".join(out)+"\n")
for k,v in S.items(): print(k, "cfg", len(v['cfg']), "rd", [len(r) for r in v['rd']])
