#!/usr/bin/env python3
# run2.py <elf> mode arg0 arg1 seed [top] [slice]: bench_entry under unicorn without per-block hooks: the code runs in slices of
# 'slice' instructions; each slice is charged to the function of the PC at its end (library functions -> the caller from LR).
import sys, subprocess, bisect, struct, os, re, time
from unicorn import *
from unicorn.arm_const import *
elf = sys.argv[1]; mode, a0, a1, seed = [int(x) for x in sys.argv[2:6]]
top = int(sys.argv[6]) if len(sys.argv) > 6 else 25
K = int(sys.argv[7]) if len(sys.argv) > 7 else 1000
R = os.environ.get('ARMPREFIX', os.path.expanduser('~/tc/root/usr/bin/arm-none-eabi-'))
subprocess.check_call([R + 'objcopy', '-O', 'binary', elf, elf + '.bin'])
img = open(elf + '.bin', 'rb').read()
syms = []
for line in subprocess.check_output([R + 'nm', '-n', '-C', elf]).decode(errors='replace').splitlines():
    p = line.split(' ', 2)
    if len(p) < 3 or p[0] == '': continue
    if p[1] in 'tTwW': syms.append((int(p[0], 16), p[2]))
saddr = [s[0] for s in syms]
def symof(a):
    i = bisect.bisect_right(saddr, a) - 1
    return syms[i][1] if i >= 0 else '?'
gsym = {}
for line in subprocess.check_output([R + 'nm', elf]).decode().splitlines():
    p = line.split()
    if len(p) == 3: gsym[p[2]] = int(p[0], 16)
mu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
BASE = 0x02000000
mu.mem_map(0, 0x10000)
mu.mem_map(BASE, 32 << 20)
io = bytearray(0x1000)
def io_read(uc, off, size, ud):
    v = int.from_bytes(io[off:off + size], 'little')
    if 0xB0 <= off < 0xE0: v &= ~(0x80000000 >> (8 * ((off & 3))))   # DMA control registers: never busy
    return v
def io_write(uc, off, size, value, ud):
    io[off:off + size] = (value & ((1 << (8 * size)) - 1)).to_bytes(size, 'little')
mu.mmio_map(0x04000000, 0x1000, io_read, None, io_write, None)
mu.mem_map(0x04001000, 0x1000000 - 0x1000)
mu.mem_map(0x0B000000, 0x10000)
mu.mem_write(BASE, img)
def w32(name, v):
    if name in gsym: mu.mem_write(gsym[name], struct.pack('<i', v))
w32('g_mode', mode); w32('g_arg0', a0); w32('g_arg1', a1); w32('g_seed', seed)
STOP = 0x00008000
mu.mem_write(STOP, b'\x1e\xff\x2f\xe1')
mu.reg_write(UC_ARM_REG_SP, BASE + (32 << 20) - 16)
mu.reg_write(UC_ARM_REG_LR, STOP)
LIBP = ('__', '____', '.divsi3', '.udivsi3', 'memset', 'memcpy', 'floorf', 'floor', 'sinf', 'cosf', 'sqrtf', 'fabs')
icount = 0
phase = [0]
prof = {}      # (phase, name) -> instructions
markers = []
def hm(uc, access, addr, size, value, ud):
    markers.append((value, icount))
    phase[0] = value
mu.hook_add(UC_HOOK_MEM_WRITE, hm, begin=gsym['g_marker'], end=gsym['g_marker'] + 3)
CLK = 0x04FFF000
FOCUS = os.environ.get('FOCUS', '')
FREEZE = os.environ.get('FREEZE')
focus = {}
TEXT0 = BASE; TEXT1 = max(saddr) + 4096
calls = {}
for cname in [c for c in os.environ.get('COUNT', '').split(',') if c]:
    for a, n in syms:
        if n.startswith(cname):
            def hc(uc, addr, size, ud, n=n):
                calls[n] = calls.get(n, 0) + 1
                if os.environ.get('CALLERS'):
                    c = symof(uc.reg_read(UC_ARM_REG_LR) & ~1); k = '   ' + n[:22] + ' <- ' + c
                    calls[k] = calls.get(k, 0) + 1
            mu.hook_add(UC_HOOK_CODE, hc, begin=a, end=a)
pc = gsym['bench_entry'] | 1
t0 = time.time()
err = None
while True:
    mu.mem_write(CLK, struct.pack('<I', (int(icount * 0.75) & 0xFFFFFFFF) if not FREEZE else 0))
    try:
        mu.emu_start(pc, STOP, count=K)
    except UcError as e:
        err = e
    pcv = mu.reg_read(UC_ARM_REG_PC)
    icount += K
    if err:
        print('ERROR', err, hex(pcv), symof(pcv), 'lr', symof(mu.reg_read(UC_ARM_REG_LR))); break
    if pcv == STOP: break
    if icount % 50000000 < K and os.environ.get('PROG'):
        fr = struct.unpack('<i', mu.mem_read(gsym['g_frames'], 4))[0] if 'g_frames' in gsym else -1
        print('progress %dM frame %d %s %x' % (icount // 1000000, fr, symof(pcv)[:80], pcv), subprocess.check_output([R + 'addr2line', '-e', elf, '-i', '%x' % pcv]).decode().replace(chr(10), ' | '), flush=True)
    n = symof(pcv)
    if n.startswith(LIBP):
        n2 = symof(mu.reg_read(UC_ARM_REG_LR) & ~1)
        if n2.startswith(LIBP):   # a library function called by another one: the first code address on the stack
            sp = mu.reg_read(UC_ARM_REG_SP)
            words = struct.unpack('<32I', mu.mem_read(sp, 128))
            for w in words:
                if TEXT0 <= w < TEXT1:
                    n3 = symof(w & ~1)
                    if not n3.startswith(LIBP): n2 = n3; break
        n = n2
    k = (phase[0], n); prof[k] = prof.get(k, 0) + K
    if FOCUS and FOCUS in n:
        a = pcv if not symof(pcv).startswith(LIBP) else (mu.reg_read(UC_ARM_REG_LR) & ~1)
        if os.environ.get('FOCUSLR'): a = mu.reg_read(UC_ARM_REG_LR) & ~1
        focus[a] = focus.get(a, 0) + K
    thumb = mu.reg_read(UC_ARM_REG_CPSR) & 0x20
    pc = pcv | (1 if thumb else 0)
for n, v in sorted(calls.items(), key=lambda x: -x[1]): print('calls %8d  %s' % (v, n[:100]))
print('time %.1fs, %.1fM instructions' % (time.time() - t0, icount / 1e6))
if 'g_text' in gsym: print('TEXT', bytes(mu.mem_read(gsym['g_text'], 256)).split(b'\0')[0].decode(errors='replace'))
if 'g_hash' in gsym: print('hash %08x' % struct.unpack('<I', mu.mem_read(gsym['g_hash'], 4))[0])
if 'g_dlWords' in gsym: print('dlWords', struct.unpack('<I', mu.mem_read(gsym['g_dlWords'], 4))[0])
if 'g_caveAir' in gsym: print('caveAir', struct.unpack('<I', mu.mem_read(gsym['g_caveAir'], 4))[0])
if 'g_counts' in gsym:
    cn = struct.unpack('<256I', mu.mem_read(gsym['g_counts'], 1024))
    src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'source', 'BlockType.h')).read()
    body = src[src.index('enum class BlockType'):]; body = body[body.index('{') + 1: body.index('};')]
    names = [m.group(1) for m in re.finditer(r'^\s*([A-Z_0-9]+)\s*(?:=\s*0)?\s*,', re.sub(r'//[^\n]*', '', body), re.M)]
    if any(cn): print('counts', ' '.join('%s:%d' % (names[i] if i < len(names) else i, c) for i, c in enumerate(cn) if c))
# per phase totals from the markers
nch = sum(1 for m, _ in markers if m == 3)
seg = {}
for i, (m, ic) in enumerate(markers):
    nxt = markers[i + 1][1] if i + 1 < len(markers) else icount
    seg[m] = seg.get(m, 0) + nxt - ic
print('phase instructions (M):', ' '.join('%d:%.2f' % (m, v / 1e6) for m, v in sorted(seg.items())), ' chunks', nch)
tot = {}
for (ph, n), v in prof.items():
    if ph == 2: tot[n] = tot.get(n, 0) + v
T = sum(tot.values()) or 1
for n, v in sorted(tot.items(), key=lambda x: -x[1])[:top]:
    print('%6.2f%% %9.0f  %s' % (100.0 * v / T, v / max(1, nch), n[:110]))

if focus:
    addrs = sorted(focus)
    out = subprocess.check_output([R + 'addr2line', '-e', elf, '-i'] + ['%x' % a for a in addrs]).decode().split('\n')
    # -i prints inline chains: take the first line per address is not exact; use non-inline query instead
    out = subprocess.check_output([R + 'addr2line', '-e', elf] + ['%x' % a for a in addrs]).decode().split('\n')
    lines = {}
    for a, l in zip(addrs, out):
        l = l.split('/')[-1]
        lines[l] = lines.get(l, 0) + focus[a]
    FT = sum(lines.values())
    print('--- lines of', FOCUS)
    for l, v in sorted(lines.items(), key=lambda x: -x[1])[:30]: print('%6.2f%%  %s' % (100.0 * v / FT, l))
