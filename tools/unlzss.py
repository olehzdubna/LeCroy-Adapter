# LeCroy LC58x LZSS decoder (Okumura variant, relative distance)
import sys
def unlzss(src, fill=0x20, N=4096, F=18):
    ring=bytearray([fill])*N; r=N-F; out=bytearray(); i=0; n=len(src)
    while i<n:
        flags=src[i]; i+=1
        for b in range(8):
            if i>=n: break
            if (flags>>b)&1:
                c=src[i]; i+=1; out.append(c); ring[r]=c; r=(r+1)&(N-1)
            else:
                if i+1>=n: i=n; break
                b0,b1=src[i],src[i+1]; i+=2
                dist=b0|((b1&0xf0)<<4); ln=(b1&0x0f)+3; pos=(r-dist)&(N-1)
                for k in range(ln):
                    c=ring[(pos+k)&(N-1)]; out.append(c); ring[r]=c; r=(r+1)&(N-1)
    return out
if __name__=='__main__':
    src=open(sys.argv[1],'rb').read()
    fill=int(sys.argv[3],0) if len(sys.argv)>3 else 0x20
    o=unlzss(src,fill); open(sys.argv[2],'wb').write(o)
    print(len(o), 'blr:',o.count(b'\x4e\x80\x00\x20'),'mflr:',o.count(b'\x7c\x08\x02\xa6'))
