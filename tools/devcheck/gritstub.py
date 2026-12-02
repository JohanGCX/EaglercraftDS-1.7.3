# Writes grit-like declaration headers (compile check only; no pixel data).
import sys, os, glob, struct
gdir, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
for p in glob.glob(os.path.join(gdir, '*.png')):
    n = os.path.basename(p)[:-4]
    w, h = struct.unpack('>II', open(p, 'rb').read(24)[16:24])
    gp = p[:-4] + '.grit'
    g = open(gp).read() if os.path.exists(gp) else ''
    bpp = 16 if 'gB16' in g else 4 if 'gB4' in g else 2 if 'gB2' in g else 8
    blen = w * h * bpp // 8
    s = [f'#ifndef GRIT_{n.upper()}_H', f'#define GRIT_{n.upper()}_H',
         f'#define {n}BitmapLen {blen}', f'extern const unsigned int {n}Bitmap[{(blen+3)//4}];']
    if bpp <= 8 and '-p!' not in g:
        pl = (1 << bpp) * 2
        s += [f'#define {n}PalLen {pl}', f'extern const unsigned short {n}Pal[{pl//2}];']
    s.append('#endif')
    open(os.path.join(out, n + '.h'), 'w').write('\n'.join(s) + '\n')
