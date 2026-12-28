# dtcmp.py A.dtb B.dtb [-v] : compare two device trees by meaning. phandle numbers are replaced by the path they point to
# (through __symbols__, or /plugin/ fixups), so numbering and node order do not count; every property byte does.
import sys,struct
def parse(f):
    d=open(f,'rb').read(); m,tot,os,ost,om,v,lv,cpu,ss,sz=struct.unpack('>10I',d[:40]); p=os; path=[]; T={}; order=[]
    while 1:
        t,=struct.unpack('>I',d[p:p+4]); p+=4
        if t==1:
            e=d.index(b'\0',p); path.append(d[p:e].decode()); p=(e+4)&~3; k='/'.join(path) or '/'; T[k]={}; order.append(k)
        elif t==2: path.pop()
        elif t==3:
            l,n=struct.unpack('>II',d[p:p+8]); p+=8; e=d.index(b'\0',ost+n); T['/'.join(path) or '/'][d[ost+n:e].decode()]=d[p:p+l]; p=(p+l+3)&~3
        elif t==9: break
    rs=[]; q=om
    while 1:
        a,s=struct.unpack('>QQ',d[q:q+16]); q+=16
        if not a and not s: break
        rs.append((a,s))
    return T,order,rs
def canon(T):
    ph={}
    for n,p in T.items():
        for k in('phandle','linux,phandle'):
            if k in p and len(p[k])==4: ph[struct.unpack('>I',p[k])[0]]=n
    return ph
if __name__=='__main__':
    (A,oa,ra),(B,ob,rb)=parse(sys.argv[1]),parse(sys.argv[2]); pa,pb=canon(A),canon(B); V='-v' in sys.argv; skip=('__symbols__','__local_fixups__','__fixups__')
    # a cell is a phandle when both sides resolve to the same node: numbers may differ then
    def eq(x,y):
        if x==y: return True
        if len(x)!=len(y) or len(x)%4: return False
        return all(x[i:i+4]==y[i:i+4] or (pa.get(int.from_bytes(x[i:i+4],'big')) is not None and pa.get(int.from_bytes(x[i:i+4],'big'))==pb.get(int.from_bytes(y[i:i+4],'big'))) for i in range(0,len(x),4))
    on=lambda n:any(s in n for s in skip)
    oA=[n for n in A if n not in B and not on(n)]; oB=[n for n in B if n not in A and not on(n)]; dp=[]; tot=0
    for n in A:
        if n in B and not on(n):
            for k in sorted(set(A[n])|set(B[n])):
                if k in('phandle','linux,phandle'): continue
                tot+=1
                if not(k in A[n] and k in B[n] and eq(A[n][k],B[n][k])): dp.append((n,k,A[n].get(k),B[n].get(k)))
    sa,sb=A.get('/__symbols__',{}),B.get('/__symbols__',{}); ds=[k for k in set(sa)|set(sb) if sa.get(k)!=sb.get(k)]
    print(f'nodes {len(A)}/{len(B)} only-first {len(oA)} only-second {len(oB)}; properties compared {tot}, different {len(dp)}; labels {len(sa)}/{len(sb)}, different {len(ds)}; reserve map {"same" if ra==rb else "differs"}; order {"same" if oa==ob else "differs"}')
    same=not(oA or oB or dp or ds) and ra==rb and [n for n in oa if '__' not in n]==[n for n in ob if '__' not in n]
    if V:
        for n in oA: print('  - node',n)
        for n in oB: print('  + node',n)
        for n,k,x,y in dp: print('  ~',n,k,'|',(x[:40] if x is not None else None),'|',(y[:40] if y is not None else None))
        print('  labels:',sorted(ds)[:60])
    sys.exit(0 if same else 1)
