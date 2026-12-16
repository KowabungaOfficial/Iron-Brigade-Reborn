#!/usr/bin/env python3
# Minimal SWF/GFX reader: display lists (with positions and names) and an AS1/AS2 bytecode listing.
# Usage: swfdump.py MOVIE.gfx   (a game .gfx file, packed or not)
import struct,sys
class Bits:
    def __init__(s,b,p=0): s.b=b; s.p=p*8
    def u(s,n):
        v=0
        for _ in range(n): v=v<<1|((s.b[s.p>>3]>>(7-(s.p&7)))&1); s.p+=1
        return v
    def s_(s,n):
        v=s.u(n); return v-(1<<n) if n and v>>(n-1) else v
    def align(s): s.p=(s.p+7)&~7
    def byte(s): return s.p>>3
def rect(b,p):
    r=Bits(b,p); n=r.u(5); v=[r.s_(n)/20 for _ in range(4)]; r.align(); return v,r.byte()
def matrix(b,p):
    r=Bits(b,p); sx=sy=1.0; r0=r1=0.0
    if r.u(1): n=r.u(5); sx=r.s_(n)/65536; sy=r.s_(n)/65536
    if r.u(1): n=r.u(5); r0=r.s_(n)/65536; r1=r.s_(n)/65536
    n=r.u(5); tx=r.s_(n)/20; ty=r.s_(n)/20; r.align(); return (sx,sy,r0,r1,tx,ty),r.byte()
def tags(b,p,end):
    while p<end:
        h=struct.unpack_from('<H',b,p)[0]; p+=2; code=h>>6; ln=h&63
        if ln==63: ln=struct.unpack_from('<I',b,p)[0]; p+=4
        yield code,p,ln; p+=ln
        if code==0: return
def cstr(b,p):
    e=b.index(b'\0',p); return b[p:e].decode('latin1'),e+1
OPS={0x04:'NextFrame',0x05:'PrevFrame',0x06:'Play',0x07:'Stop',0x0A:'Add',0x0B:'Subtract',0x0C:'Multiply',0x0D:'Divide',0x0E:'Equals',0x0F:'Less',0x10:'And',0x11:'Or',0x12:'Not',0x13:'StringEquals',0x14:'StringLength',0x17:'Pop',0x18:'ToInteger',0x1C:'GetVariable',0x1D:'SetVariable',0x20:'SetTarget2',0x21:'StringAdd',0x22:'GetProperty',0x23:'SetProperty',0x24:'CloneSprite',0x25:'RemoveSprite',0x26:'Trace',0x27:'StartDrag',0x28:'EndDrag',0x29:'StringLess',0x2A:'Throw',0x2B:'CastOp',0x2C:'ImplementsOp',0x30:'RandomNumber',0x34:'GetTime',0x3A:'Delete',0x3B:'Delete2',0x3C:'DefineLocal',0x3D:'CallFunction',0x3E:'Return',0x3F:'Modulo',0x40:'NewObject',0x41:'DefineLocal2',0x42:'InitArray',0x43:'InitObject',0x44:'TypeOf',0x45:'TargetPath',0x46:'Enumerate',0x47:'Add2',0x48:'Less2',0x49:'Equals2',0x4A:'ToNumber',0x4B:'ToString',0x4C:'PushDuplicate',0x4D:'StackSwap',0x4E:'GetMember',0x4F:'SetMember',0x50:'Increment',0x51:'Decrement',0x52:'CallMethod',0x53:'NewMethod',0x54:'InstanceOf',0x55:'Enumerate2',0x60:'BitAnd',0x61:'BitOr',0x62:'BitXor',0x63:'BitLShift',0x64:'BitRShift',0x65:'BitURShift',0x66:'StrictEquals',0x67:'Greater',0x68:'StringGreater',0x69:'Extends',
     0x81:'GotoFrame',0x83:'GetURL',0x87:'StoreRegister',0x88:'ConstantPool',0x8A:'WaitForFrame',0x8B:'SetTarget',0x8C:'GoToLabel',0x8D:'WaitForFrame2',0x8E:'DefineFunction2',0x8F:'Try',0x94:'With',0x96:'Push',0x99:'Jump',0x9A:'GetURL2',0x9B:'DefineFunction',0x9D:'If',0x9E:'Call',0x9F:'GotoFrame2'}
def actions(b,p,end,ind='  ',out=None,pool=None):
    if pool is None: pool=[]
    while p<end:
        c=b[p]; p0=p; p+=1
        if c==0: out.append(ind+'End'); return p
        d=b''; 
        if c>=0x80: ln=struct.unpack_from('<H',b,p)[0]; p+=2; d=b[p:p+ln]; p+=ln
        name=OPS.get(c,'op%02x'%c); arg=''
        if c==0x88:
            n=struct.unpack_from('<H',d,0)[0]; q=2; pool[:]=[]
            for _ in range(n): s,q=cstr(d,q); pool.append(s)
            arg='%d strings'%n
        elif c==0x96:
            q=0; vals=[]
            while q<len(d):
                t=d[q]; q+=1
                if t==0: s,q=cstr(d,q); vals.append(repr(s))
                elif t==1: vals.append('%g'%struct.unpack_from('<f',d,q)[0]); q+=4
                elif t==2: vals.append('null')
                elif t==3: vals.append('undefined')
                elif t==4: vals.append('r%d'%d[q]); q+=1
                elif t==5: vals.append('true' if d[q] else 'false'); q+=1
                elif t==6: x=d[q:q+8]; vals.append('%g'%struct.unpack('<d',x[4:]+x[:4])[0]); q+=8
                elif t==7: vals.append('%d'%struct.unpack_from('<i',d,q)[0]); q+=4
                elif t==8: i=d[q]; q+=1; vals.append(repr(pool[i]) if i<len(pool) else 'c%d'%i)
                elif t==9: i=struct.unpack_from('<H',d,q)[0]; q+=2; vals.append(repr(pool[i]) if i<len(pool) else 'c%d'%i)
                else: vals.append('?%d'%t); break
            arg=', '.join(vals)
        elif c in (0x99,0x9D): arg='%+d -> @%d'%(struct.unpack_from('<h',d,0)[0],p+struct.unpack_from('<h',d,0)[0])
        elif c==0x87: arg='r%d'%d[0]
        elif c==0x8C: arg=cstr(d,0)[0]
        elif c==0x81: arg=str(struct.unpack_from('<H',d,0)[0])
        elif c in (0x9B,0x8E):
            fn,q=cstr(d,0); n=struct.unpack_from('<H',d,q)[0]; q+=2; args=[]
            if c==0x8E:
                regs=d[q]; q+=1; flags=struct.unpack_from('<H',d,q)[0]; q+=2
                for _ in range(n): r=d[q]; q+=1; a,q=cstr(d,q); args.append('%s(r%d)'%(a,r) if r else a)
            else:
                for _ in range(n): a,q=cstr(d,q); args.append(a)
            size=struct.unpack_from('<H',d,q)[0]
            out.append('%s@%d %s %s(%s) {'%(ind,p0,name,fn,', '.join(args)))
            p=actions(b,p,p+size,ind+'    ',out,pool); out.append(ind+'}'); continue
        out.append('%s@%d %s %s'%(ind,p0,name,arg))
    return p
def walk(b,p,end,depth,out,sprites,ind=''):
    frame=1
    for code,q,ln in tags(b,p,end):
        if code==39:
            sid,fc=struct.unpack_from('<HH',b,q); out.append('%sSprite %d (%d frames)'%(ind,sid,fc)); sprites[sid]=(q,ln)
            walk(b,q+4,q+ln,depth+1,out,sprites,ind+'  ')
        elif code in (26,70):
            fl=b[q]; r=q+1
            if code==70: fl2=b[r]; r+=1
            dep=struct.unpack_from('<H',b,r)[0]; r+=2; s='%sf%d Place d%d'%(ind,frame,dep)
            if code==70 and (fl2&8 or (fl2&16 and fl&2)): cn,r=cstr(b,r); s+=' class=%s'%cn
            if fl&2: s+=' ch=%d'%struct.unpack_from('<H',b,r)[0]; r+=2
            if fl&4: m,r=matrix(b,r); s+=' at(%.1f,%.1f)'%(m[4],m[5])+(' scale(%.3f,%.3f)'%(m[0],m[1]) if m[:2]!=(1,1) else '')
            if fl&8: r=Bits(b,r); hm=r.u(1); hadd=r.u(1); n=r.u(4); 
            if fl&8:
                for k in range(4*(hm+hadd)): r.u(n)
                r.align(); r=r.byte()
            if fl&16: r+=2
            if fl&32: nm,r=cstr(b,r); s+=' name=%s'%nm
            if fl&1: s+=' (move)'
            out.append(s)
        elif code==28: out.append('%sf%d Remove d%d'%(ind,frame,struct.unpack_from('<H',b,q)[0]))
        elif code==1: frame+=1
        elif code==43: out.append('%sf%d Label %s'%(ind,frame,cstr(b,q)[0]))
        elif code==56:
            n=struct.unpack_from('<H',b,q)[0]; r=q+2
            for _ in range(n): cid=struct.unpack_from('<H',b,r)[0]; nm,r=cstr(b,r+2); out.append('%sExport %d %s'%(ind,cid,nm))
        elif code in (12,59):
            if code==59: out.append('%sInitAction for sprite %d (%d bytes)'%(ind,struct.unpack_from('<H',b,q)[0],ln))
            else: out.append('%sf%d DoAction (%d bytes)'%(ind,frame,ln))
        elif code in (2,22,32,83,37,11,33,7,34,46,84):
            cid=struct.unpack_from('<H',b,q)[0]; rc,_=rect(b,q+2); out.append('%sDef %d tag%d bounds x %.1f..%.1f y %.1f..%.1f'%(ind,cid,code,rc[0],rc[1],rc[2],rc[3]) + (' text var/name' if code==37 else ''))
        elif code>=1000: out.append('%sGFX tag %d (%d bytes)'%(ind,code,ln))
def load(path):                      # the movie's body after its 8-byte header (GFX / CFX = packed, or a body already unpacked)
    import zlib
    b=open(path,'rb').read()
    if b[:3] in (b'CFX',b'CWS'): b=zlib.decompress(b[8:])
    elif b[:3] in (b'GFX',b'FWS'): b=b[8:]
    rc,p=rect(b,0); return b,rc,p+4
if __name__=='__main__':
    b,rc,p=load(sys.argv[1]); out=['stage %s'%rc]; sprites={}
    walk(b,p,len(b),0,out,sprites); print('\n'.join(out))
def find_actions(b,p,end,want,res):
    for code,q,ln in tags(b,p,end):
        if code==39: find_actions(b,q+4,q+ln,want,res)
        elif code==59 and (want is None or struct.unpack_from('<H',b,q)[0]==want): res.append((q+2,q+ln))
        elif code==12 and want=='do': res.append((q,q+ln))
def disasm(path,sid):
    b,rc,p=load(path); res=[]; find_actions(b,p,len(b),sid,res); out=[]
    for s,e in res: actions(b,s,e,'',out)
    return out
