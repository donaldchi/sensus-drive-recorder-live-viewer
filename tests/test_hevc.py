#!/usr/bin/env python3
"""ihu/hevc, FFmpeg's HEVC decoder for the unit, on an emulated Cortex-A15 processor: are its pictures those of FFmpeg on this PC, and how
many instructions does each take? tests/hevc_unit.c is the program; this file is the processor and the memory.

  python tests/test_hevc.py [clip.hevc] [pictures]     needs: pip install unicorn capstone; ffmpeg; zig (as build.py)

Without a clip, one is made with libx265 like the DR2's live picture: 1024x576, about 0.6 Mbit/s."""
import collections
import glob
import os
import struct
import subprocess
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path[:0] = [os.path.join(ROOT, "ihu"), os.path.join(ROOT, "ihu", "hevc")]
import sources  # noqa: E402
import toolchain  # noqa: E402

OUT = os.path.join(ROOT, "build", "hevc-unit")
FFMPEG = os.environ.get("FFMPEG", "ffmpeg")


def program():
    """hevc_unit.exe for the unit's processor"""
    os.makedirs(OUT, exist_ok=True)
    tc = toolchain.Ihu(os.path.join(ROOT, "ihu", "openihu"), OUT)
    ff = tc.cc + tc.cflags + ["-mfpu=neon"] + sources.FLAGS + sources.include()
    from concurrent.futures import ThreadPoolExecutor
    def one(f):
        o = os.path.join(OUT, sources.object_name(f))
        if not os.path.isfile(o) or os.path.getmtime(o) < os.path.getmtime(f) or f.startswith(sources.HERE):
            subprocess.check_call(ff + sources.extra(f) + ["-c", "-o", o, f])
        return o
    with ThreadPoolExecutor(8) as pool: objs = list(pool.map(one, sources.sources(True)))
    unit = os.path.join(OUT, "hevc_unit.o")
    subprocess.check_call(tc.cc + tc.cflags + ["-I", sources.HERE, "-c", "-o", unit, os.path.join(HERE, "hevc_unit.c")])
    lib = tc._implib("coredll.dll", ["LocalAlloc", "LocalFree"], False)
    exe = os.path.join(OUT, "hevc_unit.exe")
    toolchain.run_rsp(toolchain.zig("lld-link"), ["/machine:arm", "/filealign:0x1000", "/subsystem:windows", "/entry:hevc_entry", "/nodefaultlib",
                                                  "/base:0x10000", "/opt:ref", "/map:" + os.path.join(OUT, "hevc_unit.map"), "/out:" + exe]
                      + objs + [unit, lib], OUT)
    return exe


def units(data):
    """access units of an Annex B stream: a new one at a parameter set, an SEI or a delimiter after pictures, or at a picture's first slice"""
    starts, i = [], 0
    while (i := data.find(b"\0\0\1", i)) >= 0:
        starts.append(i + 3); i += 3
    nals = [(s, (starts[k + 1] - 3 if k + 1 < len(starts) else len(data))) for k, s in enumerate(starts)]
    out, cur, vcl = [], [], False
    for s, e in nals:
        while e > s and data[e - 1] == 0: e -= 1
        t = data[s] >> 1 & 63
        first = t < 32 and e > s + 2 and data[s + 2] & 0x80
        if cur and ((t >= 32 and t <= 40 and vcl) or (first and vcl)): out.append(b"".join(cur)); cur, vcl = [], False
        cur.append(b"\0\0\0\1" + data[s:e])
        if t < 32: vcl = True
    if cur: out.append(b"".join(cur))
    return out


def reference(path, w, h, n):
    """a sum for each picture, as FFmpeg on this PC decodes it"""
    raw = subprocess.run([FFMPEG, "-v", "error", "-threads", "1", "-i", path, "-frames:v", str(n), "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"], capture_output=True, check=True).stdout
    size = w * h * 3 // 2
    return [zlib.adler32(raw[i:i + size]) for i in range(0, len(raw) - size + 1, size)]


class Unit:
    """the program on an emulated Cortex-A15 without an operating system: LocalAlloc and LocalFree are all it asks of one"""
    STUB, HEAP, IN, STACK = 0x70000000, 0x20000000, 0x60000000, 0x30000000

    def __init__(self, exe):
        from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
        import unicorn.arm_const as ac
        self.ac = ac
        b = open(exe, "rb").read()
        pe = struct.unpack_from("<I", b, 0x3C)[0]
        sections, = struct.unpack_from("<H", b, pe + 6); opt, = struct.unpack_from("<H", b, pe + 20)
        entry, = struct.unpack_from("<I", b, pe + 40); base, = struct.unpack_from("<I", b, pe + 52); size, = struct.unpack_from("<I", b, pe + 80)
        uc = self.uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        uc.ctl_set_cpu_model(ac.UC_CPU_ARM_CORTEX_A15)
        uc.mem_map(base, (size + 0xFFFF) & ~0xFFFF)
        for i in range(sections):
            vsize, va, rsize, raw = struct.unpack_from("<IIII", b, pe + 24 + opt + 40 * i + 8)
            uc.mem_write(base + va, b[raw:raw + min(rsize, vsize)])
        for at, n in ((self.STUB, 0x10000), (self.HEAP, 0x10000000), (self.IN, 0x400000), (self.STACK, 0x100000)): uc.mem_map(at, n)
        uc.reg_write(ac.UC_ARM_REG_C1_C0_2, uc.reg_read(ac.UC_ARM_REG_C1_C0_2) | 0xF << 20)      # the vector unit on
        uc.reg_write(ac.UC_ARM_REG_FPEXC, 1 << 30)
        word = lambda a: struct.unpack("<I", uc.mem_read(base + a, 4))[0]
        self.names, imp = [], struct.unpack_from("<I", b, pe + 24 + 96 + 8)[0]
        while imp and word(imp + 12):
            thunks, first = word(imp + 16), word(imp) or word(imp + 16)
            k = 0
            while (v := word(first + 4 * k)):
                name = bytes(uc.mem_read(base + v + 2, 40)).split(b"\0")[0].decode()
                uc.mem_write(base + thunks + 4 * k, struct.pack("<I", self.STUB + 16 * (len(self.names) + 1) | 1))      # Thumb
                self.names.append(name); k += 1
            imp += 20
        uc.mem_write(self.STUB, b"\0" * 16 + b"\x70\x47\0\0" * 4 * len(self.names))      # "bx lr" (Thumb)
        uc.hook_add(UC_HOOK_CODE, self.call, begin=self.STUB + 16, end=self.STUB + 0xFFFF)
        self.top, self.free, self.sizes = self.HEAP, collections.defaultdict(list), {}
        self.lengths, self.where, self.low = {}, collections.Counter(), self.STACK + 0x100000
        t = self.run(base + entry)
        self.open, self.push, self.close, self.most, self.used = struct.unpack("<5I", uc.mem_read(t, 20))

    def call(self, uc, at, n, _):
        name, r = self.names[(at - self.STUB) // 16 - 1], lambda i: uc.reg_read(self.ac.UC_ARM_REG_R0 + i)
        v = 0
        if name == "LocalAlloc":
            m = (r(1) + 15) & ~15
            if self.free[m]: v = self.free[m].pop(); uc.mem_write(v, bytes(m))
            else: v = self.top; self.top += m; self.sizes[v] = m
            assert self.top < self.HEAP + 0x10000000, "out of memory"
        elif name == "LocalFree":
            if r(0): self.free[self.sizes[r(0)]].append(r(0))
        else: raise SystemExit("FAILED: the program calls " + name)
        uc.reg_write(self.ac.UC_ARM_REG_R0, v)

    def run(self, at, *args):
        uc, ac = self.uc, self.ac
        for i, a in enumerate(args): uc.reg_write(ac.UC_ARM_REG_R0 + i, a)
        uc.reg_write(ac.UC_ARM_REG_SP, self.STACK + 0xFF000); uc.reg_write(ac.UC_ARM_REG_LR, self.STUB | 1)
        uc.emu_start(at | 1, self.STUB)
        return uc.reg_read(ac.UC_ARM_REG_R0)

    def count(self):
        """from now on: each piece of code between two jumps, and how often it runs"""
        from unicorn import UC_HOOK_BLOCK
        from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
        cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
        def block(uc, at, size, _):
            if (at, size) not in self.lengths: self.lengths[at, size] = sum(1 for _ in cs.disasm_lite(bytes(uc.mem_read(at, size)), at))
            self.where[at, size] += 1
            sp = uc.reg_read(self.ac.UC_ARM_REG_SP)
            if sp < self.low: self.low = sp
        self.hook = self.uc.hook_add(UC_HOOK_BLOCK, block)

    def counted(self): return sum(self.lengths[k] * v for k, v in self.where.items())

    def picture(self, au):
        """1 and the picture's sum; or what hevc_decode said"""
        self.uc.mem_write(self.IN, au + bytes(64))
        r = self.run(self.push, self.IN, len(au), self.STACK)
        r -= (r >> 31) << 32
        if r != 1: return (r,)
        y, u, v, row, uvrow, w, h = struct.unpack("<7I", self.uc.mem_read(self.STACK, 28))
        a = 1
        for k, (p, pr) in enumerate(((y, row), (u, uvrow), (v, uvrow))):
            pw, ph = (w, h) if not k else (w // 2, h // 2)
            m = bytes(self.uc.mem_read(p, pr * (ph - 1) + pw))
            for j in range(ph): a = zlib.adler32(m[j * pr:j * pr + pw], a)
        return 1, w, h, a


def functions():
    """[(address, name)] of the link map"""
    import re
    return sorted((int(m[2], 16), m[1]) for m in re.finditer(r"^ [0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{8,16})\s", open(os.path.join(OUT, "hevc_unit.map")).read(), re.M))


def made_clip():
    os.makedirs(OUT, exist_ok=True)
    p = os.path.join(OUT, "dr2-like.hevc")
    if not os.path.exists(p):
        subprocess.run([FFMPEG, "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=size=1024x576:rate=29", "-t", "3", "-c:v", "libx265", "-preset", "fast",
                        "-x265-params", "log-level=none:bframes=0:keyint=29:bitrate=600", "-bsf:v", "hevc_mp4toannexb", "-f", "hevc", p], check=True)
    return p


def main():
    import bisect
    a = [x for x in sys.argv[1:]]
    clip = a[0] if a and not a[0].isdigit() else made_clip()
    n = int(a[-1]) if a and a[-1].isdigit() else 30
    data = open(clip, "rb").read()
    aus = units(data)
    probe = subprocess.run([FFMPEG, "-hide_banner", "-i", clip], capture_output=True, text=True).stderr
    import re
    w, h = map(int, re.search(r"(\d{3,4})x(\d{3,4})", probe).groups())
    want = reference(clip, w, h, n)
    u = Unit(program())
    assert u.run(u.open) == 1, "hevc_open failed"
    counting = int(os.environ.get("COUNT", "3"))      # pictures whose instructions are counted: the emulator is many times slower so
    each, got = [], []
    import time
    for au in aus:
        if len(got) >= n: break
        if len(each) == 0 and counting: u.count()
        if len(each) == counting and u.where: u.uc.hook_del(u.hook); u.hook = None
        before, t = u.counted(), time.time()
        r = u.picture(au)
        each.append(u.counted() - before)
        print("  unit %d: %s, %.1f million instructions, %.0f s" % (len(each), r[:1], each[-1] / 1e6, time.time() - t), flush=True)
        if r[0] == 1: got.append(r[3])
        elif r[0] < 0: print("  unit %d: %d" % (len(each), r[0]))
    same = sum(1 for x, y in zip(got, want) if x == y)
    most = struct.unpack("<I", u.uc.mem_read(u.most, 4))[0]
    u.run(u.close)
    left = struct.unpack("<I", u.uc.mem_read(u.used, 4))[0]
    pics = [e for e in each if e] or [0]
    print("  %s, %dx%d: %d access units, %d pictures out, %d the same as FFmpeg on this PC" % (os.path.basename(clip), w, h, len(each), len(got), same))
    print("  million instructions each: first %.1f, then %.1f on average, %.1f at most; memory %d kB at most, %d left; stack %d bytes" %
          (pics[0] / 1e6, sum(pics[1:]) / max(1, len(pics) - 1) / 1e6, max(pics[1:] or pics) / 1e6, most // 1024, left, u.STACK + 0xFF000 - u.low))
    if "-v" in sys.argv or os.environ.get("SHOW"):
        names = functions(); at = [x for x, _ in names]; total, c = u.counted(), collections.Counter()
        for (x, k), v in u.where.items(): c[names[max(0, bisect.bisect_right(at, x) - 1)][1]] += v * u.lengths[x, k]
        for f, v in c.most_common(20): print("    %5.1f %%  %s" % (100 * v / total, f))
    ok = same == len(want) == len(got) and left == 0
    print("ok" if ok else "FAILED")
    sys.exit(not ok)


if __name__ == "__main__":
    main()
