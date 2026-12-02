# Approximate RAM taken by the grit data (bitmap + palette) of every graphics/*.png, LZ77 included (greedy GBA LZ77 like grit -gzl).
import sys, glob, os
from PIL import Image
def lz77_size(data):
    n=len(data); i=0; out=4; head={}
    while i<n:
        out+=1  # flag byte per 8 tokens (approximated below)
        for _ in range(8):
            if i>=n: break
            best=0
            key=data[i:i+3]
            for j in reversed(head.get(key,[])[-16:]):
                if i-j>4096: continue
                l=0
                while l<18 and i+l<n and data[j+l]==data[i+l]: l+=1
                if l>best: best=l
                if best==18: break
            if best>=3:
                for k in range(best): head.setdefault(data[i+k:i+k+3],[]).append(i+k)
                i+=best; out+=2
            else:
                head.setdefault(key,[]).append(i); i+=1; out+=1
    return out
tot=0; rows=[]
for p in sorted(glob.glob(os.path.join(sys.argv[1],'*.png'))):
    g=open(p[:-4]+'.grit').read() if os.path.exists(p[:-4]+'.grit') else ''
    im=Image.open(p); w,h=im.size
    bpp=16 if 'gB16' in g else 4 if 'gB4' in g else 8
    if bpp==16:
        px=im.convert('RGB').tobytes(); raw=bytes(px[k] for k in range(0,len(px),3) for _ in (0,1))  # 2 bytes/pixel proxy
    else:
        q=im.convert('RGB').quantize(1<<bpp) if im.mode!='P' else im
        raw=q.tobytes()
        if bpp==4: raw=raw[::2]
    size=lz77_size(raw) if 'gzl' in g else len(raw)
    if bpp<=8 and '-p!' not in g: size+= (1<<bpp)*2
    rows.append((size,os.path.basename(p))); tot+=size
for s,n in sorted(rows,reverse=True)[:12]: print(f"{s//1024:5d} KB {n}")
print(f"grit data total ~{tot//1024} KB")
