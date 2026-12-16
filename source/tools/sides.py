#!/usr/bin/env python3
# For every timeline (root and sprites) with an "sd" (4:3) layout frame, list the children whose x differs between the
# first layout frame (hd/default/frame 1) and sd: the HUD pieces the game anchors to the screen's sides.
# Usage: sides.py PATH/TO/Data/UI   (the game's folder of menu movies)
import sys,struct,os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import swfdump as S
def timeline(b,p,end):
    frame=1; labels={}; state={}; snaps={1:None}; names={}; chars={}; out={}
    for code,q,ln in S.tags(b,p,end):
        if code==43: labels[S.cstr(b,q)[0]]=frame
        elif code in (26,70):
            fl=b[q]; r=q+1
            if code==70: fl2=b[r]; r+=1
            dep=struct.unpack_from('<H',b,r)[0]; r+=2
            if code==70 and (fl2&8 or (fl2&16 and fl&2)): _,r=S.cstr(b,r)
            st=dict(state.get(dep,{})) if fl&1 else {}
            if fl&2: st['ch']=struct.unpack_from('<H',b,r)[0]; r+=2
            if fl&4: m,r=S.matrix(b,r); st['m']=m
            if fl&8:
                bb=S.Bits(b,r); hm=bb.u(1); ha=bb.u(1); n=bb.u(4)
                for k in range(4*(hm+ha)): bb.u(n)
                bb.align(); r=bb.byte()
            if fl&16: r+=2
            if fl&32: st['name'],r=S.cstr(b,r)
            state[dep]=st
        elif code==28: state.pop(struct.unpack_from('<H',b,q)[0],None)
        elif code==1:
            out[frame]={d:dict(v) for d,v in state.items()}; frame+=1
    return labels,out
def scan(path):
    b,rc,p=S.load(path); res=[]
    def rec(p,end,sid):
        labels,frames=timeline(b,p,end)
        sd=next((labels[k] for k in labels if k.lower()=='sd'),None)
        if sd:
            hd=next((labels[k] for k in labels if k.lower() in ('hd','default')),1)
            A,B=frames.get(hd,{}),frames.get(sd,{})
            for d in sorted(A):
                if d in B and 'm' in A[d] and 'm' in B[d]:
                    xa,xb=A[d]['m'][4],B[d]['m'][4]; sa,sb=A[d]['m'][0],B[d]['m'][0]
                    if abs(xa-xb)>0.5 or abs(sa-sb)>0.001: res.append((sid,d,A[d].get('name','?'),A[d].get('ch'),xa,xb,sa,sb,A[d]['m'][5]))
        for code,q,ln in S.tags(b,p,end):
            if code==39: rec(q+4,q+ln,struct.unpack_from('<H',b,q)[0])
    rec(p,len(b),0); return res
if __name__=='__main__':
    import glob
    for f in sorted(glob.glob(os.path.join(sys.argv[1],'*','Opt','*.gfx'))):
        r=scan(f)
        if r:
            print('==',os.path.basename(f)[:-4])
            for x in r: print('  sprite %s d%d %s ch=%s x %.1f -> sd %.1f  (y %.1f)%s'%(x[0],x[1],x[2],x[3],x[4],x[5],x[8],' xscale %.3f->%.3f'%(x[6],x[7]) if abs(x[6]-x[7])>0.001 else ''))
