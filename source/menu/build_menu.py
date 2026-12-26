#!/usr/bin/env python3
# Compiles menu.py and writes ../src/menu_data.h (only new tags; nothing from the game's own file is included)
import re,ast,struct,sys,os
os.chdir(os.path.dirname(os.path.abspath(__file__)))   # paths below are relative to menu/
from ascomp import S,op,push,C
class W:
    def __init__(s): s.b=''
    def u(s,v,n): s.b+=format(v&((1<<n)-1),'0%db'%n) if n else ''
    def out(s): s.b+='0'*(-len(s.b)%8); return bytes(int(s.b[i:i+8],2) for i in range(0,len(s.b),8))
def tag(c,d): return struct.pack('<H',c<<6|(63 if len(d)>62 else len(d)))+(struct.pack('<I',len(d)) if len(d)>62 else b'')+d
def place(depth,ch,x,y,name=None):
    w=W(); w.u(0,2); X,Y=round(x*20),round(y*20); n=max(X.bit_length(),Y.bit_length(),(~X).bit_length(),(~Y).bit_length())+1; w.u(n,5); w.u(X,n); w.u(Y,n)
    return tag(26,bytes([0x26 if name else 6])+struct.pack('<HH',depth,ch)+w.out()+(name.encode()+b'\0' if name else b''))
TOG,SLI,CHO,BTN,BG=69,79,85,28,81
P6,P7,INIT,P8,PANEL,PANEL1,PANEL6,PANEL7,PANEL8=900,901,902,903,906,907,908,909,910
exec(open('layout.py').read())
def y(t,k): return SLOTS[k]+OFF[t]
# ROW(TOG,5) in menu.py stands for where a toggle goes in row 5
src=re.sub(r'ROW\((\w+),\s*(\d+)\)',lambda m:repr(round(y(globals()[m.group(1)],int(m.group(2))),2)),open('menu.py').read()).replace('DEEPER',repr(DEEPER)).replace('LOWER',repr(LOWER))
code=C().body(ast.parse(src).body,False)
def bits(vals):                      # signed values packed with one shared width (as SWF records want)
    n=max(1,max(abs(v).bit_length() for v in vals)+1); return n
def remove(depth): return tag(28,struct.pack('<H',depth))
def page(i,rows,panel):
    d=struct.pack('<HH',i,1)+place(1,panel,0,0)
    for k,t in enumerate(rows): d+=place(10+k*20,t,{TOG:53,SLI:53,CHO:53,BTN:0}[t],y(t,k),'r%d'%k)
    d+=place(300,86,150.4,145.4,'h0')
    return tag(39,d+tag(1,b'')+tag(0,b''))
# The shared background: the Display page art (shape 81), and over its "ADVANCED" heading a second copy of the same art
# moved up so one of its row bands lands there, cut to that band by a mask (the slider's plain 222 x 8 bar, stretched).
# Rows that hold a full-width button get the column line painted over the same way, from a copy moved sideways.
# The game draws masks 16.1 units higher than placed (measured in game: test masks placed at 150, 400 and 450 all cut
# 16.1 higher, at their right size), so masks are placed that much lower. (Shapes of our own that fill a rectangle with
# the art are no way round it: they are moved too, and their fill by a different amount.)
MASK=74; MASK_DY=16.1
def place_m(depth,ch,sx,sy,tx,ty,clip=None):  # PlaceObject2 with a scaled matrix, optionally as a mask up to depth `clip`
    w=W(); w.u(1,1); SX,SY=round(sx*65536),round(sy*65536); n=bits([SX,SY]); w.u(n,5); w.u(SX,n); w.u(SY,n); w.u(0,1)
    TX,TY=round(tx*20),round(ty*20); n=bits([TX,TY]); w.u(n,5); w.u(TX,n); w.u(TY,n)
    return tag(26,bytes([0x46 if clip else 6])+struct.pack('<HH',depth,ch)+w.out()+(struct.pack('<H',clip) if clip else b''))
def cut(depth,x0,y0,x1,y1,dx,dy):    # a copy of the art moved by (dx,dy), shown only inside (x0,y0)-(x1,y1)
    return place_m(depth,MASK,(x1-x0)/222,(y1-y0)/8,x0,y0+MASK_DY,clip=depth+1)+place_m(depth+1,BG,1,1,dx,dy)
def mkpanel(cid,first=None,rows=10,buttons=()):  # background, any column-line patch from row `first` down, the strip,
    d=place(1,BG,0,0)                               # and rows under the art's ten (`buttons`: those that hold a
    if first is not None: d+=cut(2,DIV_X-DIV_W/2,LINES[first],DIV_X+DIV_W/2,LINES[10]+6,DIV_SHIFT,0)   # full-width button,
    d+=cut(4,23,STRIP_Y0,487,STRIP_Y1,0,STRIP_Y0-STRIP_SRC)                                           # so no column line)
    h=LINES[10]-LINES[9]
    for k in range(10,rows):
        dy=(k-9)*h; dep=6+(k-10)*4
        d+=cut(dep,23,LINES[k]-0.5,487,LINES[k+1]+1,0,dy)
        if k in buttons: d+=cut(dep+2,DIV_X-DIV_W/2,LINES[k]-0.5,DIV_X+DIV_W/2,LINES[k+1]+1,DIV_SHIFT,dy)
    return tag(39,struct.pack('<HH',cid,1)+d+tag(1,b'')+tag(0,b''))
panel=mkpanel(PANEL,None,12)+mkpanel(PANEL1,5,11,(10,))+mkpanel(PANEL6,None,13,(12,))+mkpanel(PANEL7,None,13,(10,11,12))+mkpanel(PANEL8)
defs=page(P6,ROWS6,PANEL6)+page(P7,ROWS7,PANEL7)+page(P8,ROWS8,PANEL8)
places=place(360,P6,-23,0,'page6')+place(365,P7,-23,0,'page7')+place(370,P8,-23,0,'page8')
# Display page (sprite 88): the composite background with an eleventh and twelfth row, no "ADVANCED" heading, Borderless
# Window under Fullscreen, TAA and TAA Sharpness under the game's own anti-aliasing.
p3=remove(1)+place(1,PANEL,0,0)+remove(103)+place(120,TOG,53,y(TOG,4),'gp_borderless')+place(123,TOG,53,y(TOG,9),'gp_taa')+place(124,SLI,53,y(SLI,10),'gp_taasharp')
# Settings & Controls (sprite 98): the composite background, Controller Sensitivity, and the Gyro Aiming and Graphics
# Options buttons.
p1=remove(1)+place(1,PANEL1,0,0)+place(121,SLI,53,y(SLI,3),'gp_padsens')+place(122,BTN,0,y(BTN,10),'gp_graphics')+place(123,BTN,0,y(BTN,7),'gp_gyro')
init=tag(39,struct.pack('<HH',INIT,0)+tag(0,b''))+tag(59,struct.pack('<H',INIT)+code+b'\0')
def arr(n,b): return 'static const unsigned char %s[%d] = {\n%s\n};\n'%(n,len(b),'\n'.join('    '+','.join(str(x) for x in b[i:i+32])+',' for i in range(0,len(b),32)))
open('../src/menu_data.h','w').write('// Generated by menu/build_menu.py\n#define MENU_SUM 0xf247f598u   // the September 2015 Options.gfx, unpacked\n'+arr('kMenuPanel',panel)+arr('kMenuPages',defs)+arr('kMenuPlaces',places)+arr('kMenuPage3',p3)+arr('kMenuPage1',p1)+arr('kMenuScript',init))
print('panel',len(panel),'pages',len(defs),'places',len(places),'script',len(init))
