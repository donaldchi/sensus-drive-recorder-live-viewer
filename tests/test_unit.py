#!/usr/bin/env python3
"""Runs SensusDash.exe, the very file for the unit, in an ARM emulator, against the pretended camera (fakecam.py) over real sockets.

  python build.py && python tests/test_unit.py [story] [-v]        needs: pip install "unicorn>=2", ffmpeg

Windows CE, Qt, OpenGL ES and the decoder are stand-ins, from CarPlay Core's tests/test_unit.py (GPL 2.0). So this shows that the program does what
it should with them, not that the unit behaves like them, and nothing about its speed. Time is real, as the camera's is."""
import json
import os
import re
import select
import shutil
import socket
import struct
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

STORIES = ["live", "clip", "large", "numbered", "nobody", "refused", "dr2"]
if len(sys.argv) < 2 or sys.argv[1] not in STORIES:
    with ThreadPoolExecutor(len(STORIES)) as pool:       # each story is a program of its own
        done = list(pool.map(lambda s: subprocess.run([sys.executable, __file__, s] + sys.argv[1:], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT), STORIES))
    print("".join(d.stdout for d in done), end="")
    sys.exit("FAILED" if any(d.returncode for d in done) else 0)

from unicorn import Uc, UcError, UC_ARCH_ARM, UC_HOOK_BLOCK, UC_HOOK_CODE, UC_HOOK_MEM_WRITE, UC_MODE_THUMB  # noqa: E402
from unicorn.arm_const import *  # noqa: E402, F403

CASE, VERBOSE = sys.argv[1], "-v" in sys.argv
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import clips  # noqa: E402
import fakecam  # noqa: E402
STORY = CASE
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PKG = os.path.join(ROOT, "build", "pkg")
UNIT = os.path.join(os.path.dirname(PKG), "test", CASE)
MANIFEST = open(os.path.join(PKG, "ManifestFile.ini"), "rb").read().decode("utf-16")
EXE, APP_ID = re.search(r'ViewProcessName\s*= "([^"]+)"', MANIFEST).group(1), re.search(r"PackageID\s*= (0x\w+)", MANIFEST).group(1)
HOME = "\\HDD3\\Qt\\%s\\" % APP_ID
STUBS, HEAP, HEAP_SIZE, STACKS, STACK, BACK, SHARED = 0x70000000, 0x20000000, 0x08000000, 0x60000000, 0x100000, 0x700FFF00, 0x58000000
R = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
NEVER = float("inf")


def real(path): return os.path.join(UNIT, *[p for p in path.split("\\") if p])


def put(path, data=b""):
    os.makedirs(os.path.dirname(real(path)), exist_ok=True)
    open(real(path), "wb").write(data)


shutil.rmtree(UNIT, ignore_errors=True)
shutil.copytree(PKG, real(HOME + "app"))

# ---- the processor and its memory ----
uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
uc.reg_write(UC_ARM_REG_C1_C0_2, uc.reg_read(UC_ARM_REG_C1_C0_2) | (0xF << 20))
uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
u32 = lambda a: struct.unpack("<I", uc.mem_read(a, 4))[0]
i32 = lambda a: struct.unpack("<i", uc.mem_read(a, 4))[0]
s32 = lambda v: v - (1 << 32) if v >> 31 else v
w32 = lambda a, *v: uc.mem_write(a, struct.pack("<%dI" % len(v), *[x & 0xFFFFFFFF for x in v]))
wput = lambda a, t: uc.mem_write(a, t.encode("utf-16le") + b"\0\0")
for at, n in ((HEAP, HEAP_SIZE), (STUBS, 0x100000), (STACKS, 32 * STACK), (SHARED, 0x100000)): uc.mem_map(at, n)
heap_at, sizes, spare = HEAP, {}, {}


def cstr(a):
    b = b""
    while b"\0" not in b: b += bytes(uc.mem_read(a + len(b), 16))
    return b[:b.index(b"\0")].decode("latin-1")


def wstr(a, n=None):
    out = ""
    while n is None or len(out) < n:
        c = struct.unpack("<H", uc.mem_read(a + 2 * len(out), 2))[0]
        if n is None and not c: break
        out += chr(c)
    return out


def alloc(n):
    global heap_at
    n = max(8, (n + 7) & ~7)
    if spare.get(n): a = spare[n].pop(); uc.mem_write(a, b"\0" * n)
    else:
        a, heap_at = heap_at, heap_at + n + 16
        assert heap_at < HEAP + HEAP_SIZE, "out of memory"
        uc.mem_write(a + n, b"\xA5" * 16)                # a fence behind each block
    sizes[a] = n
    return a


# ---- the program ----
exe = open(os.path.join(PKG, EXE), "rb").read()
pe = struct.unpack_from("<I", exe, 0x3C)[0]
opt = pe + 24
entry, base = struct.unpack_from("<I", exe, opt + 16)[0], struct.unpack_from("<I", exe, opt + 28)[0]
uc.mem_map(base, (struct.unpack_from("<I", exe, opt + 56)[0] + 0xFFF) & ~0xFFF)
for i in range(struct.unpack_from("<H", exe, pe + 6)[0]):
    vs, va, rs, ro = struct.unpack_from("<4I", exe, opt + struct.unpack_from("<H", exe, pe + 20)[0] + 40 * i + 8)
    uc.mem_write(base + va, exe[ro:ro + min(rs, vs)])
names, by_name = [], {}


def stub(name):
    if name not in by_name:
        by_name[name] = STUBS + 4 * len(names)
        uc.mem_write(by_name[name], b"\x70\x47\x00\xbf")      # bx lr
        names.append(name)
    return by_name[name] | 1


o = base + struct.unpack_from("<I", exe, opt + 104)[0]
while u32(o + 12):
    ilt, iat, k = base + (u32(o) or u32(o + 16)), base + u32(o + 16), 0
    while u32(ilt + 4 * k):
        n = cstr(base + u32(ilt + 4 * k) + 2)
        w32(iat + 4 * k, alloc(32) if n.startswith("?staticMetaObject") else stub(n))
        k += 1
    o += 20

# ---- threads: one runs until it waits ----
BEGAN = time.monotonic()
real_now = lambda: 1000 + (time.monotonic() - BEGAN) * 1000
now, stop, in_call, ended = 1000.0, None, 0, None
threads, current, stacks, born, pending = [], None, list(range(32)), [], []      # born: function, argument, handle


class Thread:
    def __init__(self, fn, args, name):
        self.name, self.wake, self.on, self.then, self.waits_for, self.handle = name, now, None, None, None, 0
        self.place = stacks.pop(0)
        for r in R: uc.reg_write(r, 0)
        for r, a in zip(R, args): uc.reg_write(r, a & 0xFFFFFFFF)
        sp = STACKS + STACK * (self.place + 1) - 64
        for i, a in enumerate(args[4:]): w32(sp + 4 * i, a)
        uc.reg_write(UC_ARM_REG_SP, sp)
        uc.reg_write(UC_ARM_REG_LR, BACK | 1)
        uc.reg_write(UC_ARM_REG_PC, fn)
        self.ctx, self.pc = uc.context_save(), fn


def run(t, result=None):
    global current, stop
    current, stop = t, None
    work["wakes"] += 1
    uc.context_restore(t.ctx)
    if result is not None: uc.reg_write(R[0], result & 0xFFFFFFFF)
    try: uc.emu_start(t.pc, BACK)
    except UcError as e:
        print("CRASH in", t.name, e, "pc %x lr %x sp %x" % tuple(uc.reg_read(r) for r in (UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_SP)))
        raise
    if stop is None:
        t.wake = NEVER
        if t in threads: threads.remove(t)
        stacks.append(t.place); events[t.handle] = True
        return "ended"
    t.pc, t.ctx = uc.reg_read(UC_ARM_REG_LR), uc.context_save()
    if stop != "Wait": t.waits_for = None
    return stop


def pause(why, until_, on=None, then=None):
    global stop
    assert not in_call, "the first thread waits in " + why
    assert not held, "asleep with the unit's lock %s" % held
    stop = why
    current.wake, current.on, current.then = until_, on, then
    uc.emu_stop()


def call(fn, *args):
    """a function of the program on the first thread, which waits in exec()"""
    global in_call, current
    before, current = current, gui
    uc.context_restore(gui.ctx)
    for r, v in zip(R, args): uc.reg_write(r, v & 0xFFFFFFFF)
    uc.reg_write(UC_ARM_REG_LR, BACK | 1)
    in_call = 1
    uc.emu_start(fn, BACK)
    in_call = 0; current = before
    return uc.reg_read(R[0])


# ---- the stand-ins ----
work = dict.fromkeys(("wakes", "calls", "gl", "written", "uploaded", "looks", "log", "code", "redraws"), 0)      # what the program did, for speed()
files, events, next_handle, locks, last_error, held, soon_done = {}, {}, 100, {}, 0, [], []
props, links, timers, drawn, updates, tiles = {}, {}, {}, {}, 0, []
came, out_at, late, rows = 0, None, [], []                                   # signals on their way to the window's thread; when a picture was decoded; how long each took to be drawn
layout = (0, 0, 0, 0, 0, 0, 0)
running, free_mb = ["nk.exe", "QtArbiter.exe", "DiPO.exe", EXE], 2000
owned = []                                                                   # names that other programs have
MAY_WRITE = re.compile(re.escape(HOME) + r"data|^\\UH\d\\Dashcam-logs\\view-\d+\.log$", re.I)


class Decoder:
    comp, cb, state, ports, buffers, inputs, free_out, given, made, freed, delay, deaf, ready = 0, 0, 1, {}, {0: [], 1: []}, [], [], [], 0, 0, 0, False, 0
    use, open_ = "", 0


def arg(i): return uc.reg_read(R[i]) if i < 4 else u32(uc.reg_read(UC_ARM_REG_SP) + 4 * (i - 4))


def handle(v):
    global next_handle
    next_handle += 4
    files[next_handle] = v
    return next_handle


def changes(path):
    assert MAY_WRITE.match(path), "it writes to " + path
    return real(path)


def find_data(a, d, name):
    p = os.path.join(d, name)
    uc.mem_write(a, b"\0" * 560)
    w32(a, 0x10 if os.path.isdir(p) else 0x80); w32(a + 28, 0, os.stat(p).st_size)
    wput(a + 40, name)


def omx_state(d, new): d.state = new; pending.append((u32(d.cb), (d.comp, 0, 0, 0, new, 0)))


def on_call(_uc, at, _size, _):
    global updates, last_error, came, out_at
    n = names[(at - STUBS) // 4]
    r = 0
    if n not in ("EnterCriticalSection", "LeaveCriticalSection"): work["calls"] += 1
    if n[:2] == "gl": work["gl"] += 1
    if n == "memcpy": work["written"] += arg(2)
    elif n == "glTexSubImage2D": work["uploaded"] += arg(4) * arg(5) * {0x1909: 1, 0x190A: 2}.get(arg(6), 4)
    elif n == "ReadProcessMemory": work["looks"] += 1
    elif n == "WriteFile": work["log"] += arg(2)
    if n.startswith("omx."): dec = Decoder; assert dec.use and dec.comp == arg(0)
    elif n == "OMX_Deinit": assert not Decoder.use
    if n == "EnterCriticalSection":
        o = locks.get(arg(0))
        assert o is None or o[0] is current, "%s waits for a lock that %s holds while it sleeps" % (current.name, o[0].name)
        locks[arg(0)] = (current, (o[1] if o else 0) + 1); return
    if n == "LeaveCriticalSection":
        o = locks[arg(0)]; assert o[0] is current
        locks[arg(0)] = (current, o[1] - 1) if o[1] > 1 else None; return
    if n == "GetTickCount": r = int(max(now, real_now()))
    elif n == "LocalAlloc": r = alloc(arg(1))
    elif n == "LocalFree": spare.setdefault(sizes.pop(arg(0)), []).append(arg(0))
    elif n == "memcpy": uc.mem_write(arg(0), bytes(uc.mem_read(arg(1), arg(2)))); return
    elif n == "Sleep": return pause("Sleep", now + max(1, arg(0)))
    elif n == "CreateEventW": r = handle("event " + (wstr(arg(3)) if arg(3) else "")); events[r] = bool(arg(2))
    elif n == "CreateMutexW": r = handle("mutex " + (wstr(arg(2)) if arg(2) else "")); last_error = 183 if arg(2) and wstr(arg(2)) in owned else 0
    elif n == "ReleaseMutex": held.remove(files[arg(0)]); r = 1
    elif n == "EventModify":
        events[arg(0)] = arg(1) == 3; r = 1
    elif n == "WaitForSingleObject":
        e, ms = arg(0), arg(1)
        if files[e][:5] == "mutex": held.append(files[e]); uc.reg_write(R[0], 0); return      # pause() sees to it that none is held in sleep

        def end():
            if events.get(e): events[e] = False; return 0
            return 258
        pass
        return pause("Wait", NEVER if ms == 0xFFFFFFFF else now + ms, lambda: events.get(e), end)
    elif n in ("GetLocalTime", "GetSystemTime"): uc.mem_write(arg(0), struct.pack("<8H", 2026, 12, 6, 26, 12, 30, 15, 0))
    elif n == "GetLastError": r = last_error
    elif n == "SetLastError": last_error = arg(0)
    elif n == "GetDiskFreeSpaceExW": uc.mem_write(arg(1), struct.pack("<Q", free_mb << 20)); r = 1
    elif n == "GetModuleFileNameW": wput(arg(1), HOME + "app\\" + EXE); r = len(HOME) + 4 + len(EXE)
    # files
    elif n == "CreateFileW":
        name, w, how = wstr(arg(0)), arg(1) & 0x40000000, arg(4)
        p = changes(name) if w else real(name)
        try:
            r = handle(open(p, "rb" if not w else "r+b" if how == 3 or how == 4 and os.path.exists(p) else "w+b"))
        except OSError: r, last_error = 0xFFFFFFFF, 2
    elif n == "ReadFile": d = files[arg(0)].read(arg(2)); uc.mem_write(arg(1), d); w32(arg(3), len(d)); r = 1
    elif n == "WriteFile": files[arg(0)].write(bytes(uc.mem_read(arg(1), arg(2)))); w32(arg(3), arg(2)); r = 1
    elif n == "SetFilePointer": files[arg(0)].seek(s32(arg(1)), arg(3)); r = files[arg(0)].tell()
    elif n == "GetFileSize":
        f = files[arg(0)]
        if f.writable(): f.flush()
        r = os.fstat(f.fileno()).st_size
    elif n == "FlushFileBuffers": files[arg(0)].flush(); r = 1
    elif n in ("CloseHandle", "CloseToolhelp32Snapshot", "FindClose"):
        f = files.pop(arg(0), None); r = 1
        if hasattr(f, "close"): f.close()
    elif n in ("DeleteFileW", "MoveFileW", "CreateDirectoryW"):
        p = changes(wstr(arg(0)))
        try: os.remove(p) if n[0] == "D" else os.mkdir(p) if n[0] == "C" else os.rename(p, changes(wstr(arg(1)))); r = 1
        except OSError: pass
    elif n == "GetFileAttributesW": p = real(wstr(arg(0))); r = 0xFFFFFFFF if not os.path.exists(p) else 0x10 if os.path.isdir(p) else 0x80
    elif n == "FindFirstFileW":
        d, _, pat = wstr(arg(0)).rpartition("\\")
        d = real(d); pat = pat.rstrip("*").lower()
        got = sorted(f for f in os.listdir(d) if f.lower().startswith(pat)) if os.path.isdir(d) else []
        if got: find_data(arg(1), d, got[0]); r = handle([d, got[1:]])
        else: r = 0xFFFFFFFF
    elif n == "FindNextFileW":
        d, rest = files[arg(0)]
        if rest: find_data(arg(1), d, rest.pop(0)); r = 1
    elif n == "wsprintfW":
        f, k, out, i = wstr(arg(1)), 2, "", 0
        while i < len(f):
            if f[i] != "%": out += f[i]; i += 1; continue
            j = i + 1
            while f[j] in "0123456789": j += 1
            out += wstr(arg(k)) if f[j] == "s" else ("%" + f[i + 1:j + 1]) % arg(k); k += 1; i = j + 1
        wput(arg(0), out); r = len(out)
    # programs and libraries
    elif n == "CreateThread": r = handle("thread"); events[r] = False; born.append((arg(2), arg(3), r)); arg(5) and w32(arg(5), 0x500)
    elif n in ("CeSetThreadPriority", "AddVectoredExceptionHandler"): r = 1
    elif n == "LoadLibraryW": r = handle(wstr(arg(0)))
    elif n == "GetProcAddressW": r = stub(wstr(arg(1)))
    elif n == "CreateToolhelp32Snapshot": r = handle([list(enumerate(running)), 0])
    elif n in ("Process32First", "Process32Next"):
        have, i = s = files[arg(0)]
        s[1] += 1
        if i < len(have): a = arg(1); assert u32(a) == 564, u32(a); r = 1; w32(a + 8, 0x100 + have[i][0]); wput(a + 36, have[i][1])
    # sockets
    elif n in Net.CALLS:
        r = Net.CALLS[n]()
        if r is None: return
    # the firewall
    elif n == "FwpmEngineOpen0": w32(arg(4), 0x77); r = 0
    elif n == "FwpmSubLayerAdd0": r = 0
    elif n == "FwpmFilterAdd0":
        f, c = arg(1), u32(arg(1) + 84)
        assert arg(0) == 0x77 and u32(f + 88) == 0x1002 and u32(f + 80) == 2 and u32(f + 24) == 8, "a rule that is no hard permit"
        assert (u32(c + 20), u32(c + 24), u32(c + 28 + 20)) == (1, 6, 2); Net.allowed.append(u32(c + 28 + 24)); r = 0
    # the decoder
    elif n == "OMX_FreeHandle": dec = Decoder; assert dec.comp == arg(0); assert not any(dec.buffers.values()); dec.freed += 1; dec.use = ""
    elif n == "OMX_GetHandle":
        assert cstr(arg(1)) == "OMX.RENESAS.VIDEO.DECODER.H264"
        dec = Decoder; assert not dec.use; dec.use = "used"
        c = dec.comp = alloc(0x80); dec.cb = arg(3); dec.state = 1; dec.inputs = []; dec.free_out = []; dec.buffers = {0: [], 1: []}
        dec.ports = {0: [0x60, 0, 0, 0, 4, 2, 0x80000] + [0] * 17, 1: [0x60, 0, 1, 1, 6, 4, 1 << 20] + [0] * 17}
        for off, f in ((0x14, "omx.command"), (0x18, "omx.get"), (0x1C, "omx.set"), (0x38, "omx.allocate"), (0x3C, "omx.free"), (0x40, "omx.empty"), (0x44, "omx.fill")): w32(c + off, stub(f))
        w32(arg(0), c)
    elif n == "omx.command": omx_state(dec, arg(2)) if arg(2) != 2 or dec.state == 3 else setattr(dec, "want_idle", True)
    elif n in ("omx.get", "omx.set"):
        what, a = arg(1), arg(2)
        if what == 0x01000004: w32(a + 8, 2, 0)
        elif what == 0x02000001:
            p = dec.ports[u32(a + 8)]
            if n == "omx.get": w32(a, *p)
            else:
                p[:] = struct.unpack("<24I", uc.mem_read(a, 96))
                if p[2]: p[6] = p[14] * p[15] * 3 // 2
    elif n == "omx.allocate":
        b = alloc(0x4C); w32(b, 0x4C, 0, alloc(arg(4)), arg(4)); w32(arg(1), b); dec.buffers[arg(2)].append(b)
        if sum(len(x) for x in dec.buffers.values()) == 10: omx_state(dec, 2)
    elif n == "omx.free": assert dec.state == 1; b = arg(2); dec.buffers[arg(1)].remove(b); [spare.setdefault(sizes.pop(x), []).append(x) for x in (u32(b + 8), b)]
    elif n == "omx.fill": dec.free_out.append(arg(1))
    elif n == "omx.empty": b = arg(1); assert dec.state == 3; dec.inputs.append((bytes(uc.mem_read(u32(b + 8), u32(b + 0x10))), b)); assert u32(b + 0x40) == 0x10
    # Qt
    elif n == "?fromWCharArray@QString@@SA?AV1@PBGH@Z": t = wstr(arg(1), arg(2)); a = alloc(2 * len(t) + 2); wput(a, t); w32(arg(0), a); r = arg(0)
    elif n.startswith("?utf16@"): r = u32(arg(0))
    elif n.startswith("?fromLocalFile"): w32(arg(0), u32(arg(1))); r = arg(0)
    elif n.startswith("?setSource"): props["source"] = wstr(u32(arg(1)))
    elif n == "??0QVariant@@QAA@H@Z": w32(arg(0), arg(1)); r = arg(0)
    elif n == "??0QVariant@@QAA@ABVQString@@@Z": w32(arg(0), u32(arg(1))); r = arg(0)
    # the unit's network framework
    elif n.startswith("?GetInstance@QVICIF"): r = 0x7000F100
    elif n.startswith("?setProperty"): k = cstr(arg(1)); props[k] = wstr(u32(arg(2))) if k in ("status", "files") else i32(arg(2)); r = 1
    elif n.startswith("?rootObject"): r = 0x7000F000
    elif n.startswith("?connect@"): links[cstr(arg(2))[1:]] = (arg(3), cstr(arg(4))[1:], arg(5)); w32(arg(0), 1); r = arg(0)
    elif n.startswith("?startTimer"): timers[len(timers) + 1] = [arg(1), now + arg(1), arg(0)]; r = len(timers)
    elif n.startswith("?killTimer"): timers[arg(1)][1] = NEVER
    elif n.startswith("?timerId"): r = u32(arg(0))
    elif n.startswith("?update@"): updates += 1; work["redraws"] += 1
    elif n.startswith("?activate@"): assert links["came()"][2] == 2, "not queued: it would run on the decoder's thread"; came += 1
    elif n.startswith("?exec@"): return pause("exec", NEVER)
    elif n == "?getWidgetAttribute@QIVIBuiltInSystemUI@@QBA?AUSystemUI_LayoutInfo@@XZ": w32(arg(1), *layout); r = arg(1)
    elif n.startswith("?requestGetStartUp"): w32(arg(1), 0, 0, 0, 0); r = arg(1)
    elif n.startswith("?registerApp"): tiles.append(wstr(u32(arg(1))))
    elif n.startswith("??0"): r = arg(0)
    # OpenGL ES
    elif n in ("glGetShaderiv", "glGetProgramiv"): w32(arg(2), 1)
    elif n == "glGetIntegerv": w32(arg(1), *((0, 0, 768, 1024) if arg(0) == 0x0BA2 else (4,) if arg(0) == 0x0CF5 else (7,)))
    elif n in ("glGetString", "eglQueryString"):       # a long list, as real ones are
        t = b" ".join(b"GL_TEST_extension_%d" % i for i in range(60)) + b"\0"; r = alloc(len(t)); uc.mem_write(r, t)
    elif n == "eglGetCurrentDisplay": r = 1
    elif n == "eglGetProcAddress": r = stub("found") if "Image" in cstr(arg(0)) else 0
    elif n == "glGetVertexAttribiv": w32(arg(2), 0)
    elif n in ("glCreateShader", "glCreateProgram"): r = 5
    elif n == "glGenTextures": drawn["textures"] = drawn.get("textures", 10) + 1; assert arg(0) == 1; w32(arg(1), drawn["textures"])
    elif n == "glBindTexture": drawn["bound"] = arg(1)
    elif n == "glFinish": drawn["finished"] = drawn.get("finished", 0) + 1
    elif n == "glTexImage2D": drawn[arg(6)] = (arg(3), arg(4), bytes(uc.mem_read(arg(8), 8)))
    elif n == "glTexSubImage2D": drawn.setdefault("into", []).append(drawn["bound"]); arg(6) != 0x1908 and rows.append(bytes(uc.mem_read(arg(8), 8)))
    elif n.startswith("?setSamples@"): props["samples"] = arg(1)
    elif n == "glUniform3fv": drawn["hole"] = struct.unpack("<3f", uc.mem_read(arg(2), 12))
    elif n == "glUniform2fv": drawn["part"] = struct.unpack("<2f", uc.mem_read(arg(2), 8))
    elif n == "glViewport": drawn["last"] = tuple(arg(i) for i in range(4))
    elif n == "glDrawArrays": drawn["at"] = drawn["last"]; drawn["n"] = drawn.get("n", 0) + 1; drawn["when"] = now; out_at is not None and late.append(now - out_at); out_at = None
    uc.reg_write(R[0], int(r) & 0xFFFFFFFF)


uc.hook_add(UC_HOOK_CODE, on_call, begin=STUBS, end=STUBS + 0xEFFF)


class Net:
    """ws2.dll: the camera's address is this PC, on ports of this story; nobody is anywhere else"""
    AT, SHIFT, allowed, open_, error, tried, DR2 = "192.168.169.1", 0, [], {}, 0, [], False      # DR2: a pretended DR2 is there too

    def connect():
        a = bytes(uc.mem_read(arg(1), 8)); family, port, ip = struct.unpack("<H", a[:2])[0], struct.unpack(">H", a[2:4])[0], socket.inet_ntoa(a[4:])
        assert family == 2; Net.tried.append(ip)
        if port not in Net.allowed or STORY == "refused": Net.error = 10013; return -1
        s = Net.open_[arg(0)]
        dr2 = port in (7878, 8787)
        if ip != Net.AT or (dr2 and not Net.DR2): Net.error = 10035; s[1] = "nobody"; return -1
        s[0].connect(("127.0.0.1", port + Net.SHIFT if port < 1024 or dr2 else port)); s[1] = "there"; Net.error = 10035; return -1

    def new(): h = handle("socket"); Net.open_[h] = [socket.socket(), ""]; return h
    def close(): Net.open_.pop(arg(0))[0].close(); return 0

    def ready():
        read, write, bad, t = arg(1), arg(2), arg(3), arg(4); ms = u32(t) * 1000 + u32(t + 4) // 1000; s = Net.open_[u32((read or write) + 4)]
        on = lambda: s[1] == "there" and any(select.select([s[0]] if read else [], [s[0]] if write else [], [], 0)[:2])
        def end():
            yes = on()
            if bad: w32(bad, 0)
            w32(read or write, int(yes)); return int(yes)
        pause("select", real_now() + ms, on, end)

    def recv(): d = Net.open_[arg(0)][0].recv(arg(2)); uc.mem_write(arg(1), d); return len(d)
    def send():
        try: return Net.open_[arg(0)][0].send(bytes(uc.mem_read(arg(1), arg(2))))
        except OSError: return -1
    def option(): w32(arg(3), 0); return 0
    def name(): uc.mem_write(arg(1), struct.pack("<HH", 2, 0) + socket.inet_aton("192.168.42.6") + bytes(8)); w32(arg(2), 16); return 0
    CALLS = {"WSAStartup": lambda: 0, "WSAGetLastError": lambda: Net.error, "socket": new, "connect": connect, "closesocket": close, "select": ready, "recv": recv, "send": send, "ioctlsocket": lambda: 0, "getsockopt": option, "getsockname": name}


def decode(d_):
    global out_at
    while d_.state == 3 and d_.inputs and d_.free_out and now >= d_.ready:
        d_.ready = now + d_.delay
        d, b = d_.inputs.pop(0)
        d_.given.append(d)
        pending.append((u32(d_.cb + 4), (d_.comp, 0, b)))
        if d_.deaf: continue
        out, p = d_.free_out.pop(0), d_.ports[1]
        for i in range(0, p[14] * p[13], p[14] * 100): uc.mem_write(u32(out + 8) + i, b"\x51" * 8)
        uc.mem_write(u32(out + 8) + p[14] * p[15], b"\xC0" * 8)
        for at in (0, p[14] * p[15]): uc.mem_write(u32(out + 8) + at + p[14] * 3, bytes((7 * i + d_.made) % 251 for i in range(p[14])))      # a row of its own in each picture
        w32(out + 0x10, p[14] * p[15] * 3 // 2); w32(out + 0x38, u32(b + 0x38), u32(b + 0x3C)); w32(out + 0x40, 0x10); d_.made += 1
        pending.append((u32(d_.cb + 8), (d_.comp, 0, out))); out_at = now


# ---- Qt's side of the signals: the slot is found by name in the program's hand-written meta-object, as Qt does it ----
SCRATCH = alloc(256)


def emit(signal, *values):
    receiver, slot, _how = links[signal]
    meta = call(u32(u32(receiver)), receiver)
    strings, data = u32(meta + 4), u32(meta + 8)
    text = lambda i: bytes(uc.mem_read(strings + 16 * i + i32(strings + 16 * i + 12), i32(strings + 16 * i + 4))).decode()
    ids = {text(u32(data + 4 * (u32(data + 20) + 5 * i))) + "()": i for i in range(u32(data + 16))}
    w32(SCRATCH, 0, *[SCRATCH + 64 + 4 * i for i in range(len(values))])
    if values: w32(SCRATCH + 64, *values)
    call(u32(meta + 12), receiver, 0, ids[slot], SCRATCH)


def advance(ms):
    """lets the unit run for this long"""
    global now, updates, came
    end = now + ms
    while True:
        decode(Decoder)
        for x in sorted((x for x in soon_done if x[0] <= now), key=lambda x: x[0]): soon_done.remove(x); x[1]()
        while pending: fn, a = pending.pop(0); threads.append(Thread(fn, a, "callback"))
        while born: fn, a, h = born.pop(0); threads.append(Thread(fn, (a,), "thread at %x" % fn)); threads[-1].handle = h
        ran = False
        for t in list(threads):
            if t in threads and (t.wake <= now or (t.on and t.on())):
                then, t.on, t.then = t.then, None, None
                run(t, then() if then else None); ran = True
        for i, t in list(timers.items()):
            if t[1] <= now: t[1] = now + t[0]; w32(SCRATCH + 128, i); call(u32(u32(t[2]) + 24), t[2], SCRATCH + 128)
        while came: came -= 1; emit("came()")
        if updates: updates = 0; emit("afterRendering()"); emit("frameSwapped()")
        if ran and any(t.wake <= now or (t.on and t.on()) for t in threads) or born or pending: continue
        if now >= end: return
        soon = [end] + [t.wake for t in threads if t.wake > now] + [t[1] for t in timers.values() if t[1] > now] + [x[0] for x in soon_done]
        soon += [Decoder.ready] * (Decoder.ready > now)
        time.sleep(max(.0005, min(.004, (min(soon) - real_now()) / 1000))); now = max(now, real_now())


def until(what, ms=20000):
    end = now + ms
    while now < end and not what(): advance(50)
    return bool(what())


def place(state):
    global layout
    layout = {2: (0, 0, 0, 0, 0, 0, 2), 3: (8, 320, 748, 576, 8, 499, 3), 4: (10, 56, 748, 856, 10, 56, 4)}[state]
    emit("notifyWillSetWidgetState()"); advance(100); emit("notifyDidSetWidgetState()")


def the_log():
    d = real(HOME + "data\\out")
    return "".join(open(os.path.join(d, f), encoding="latin-1", newline="").read() for f in sorted(os.listdir(d)))


fails = []


def check(what, ok, detail=""):
    print(("ok    " if ok else "FAILED") + " " + STORY + ": " + what + ("" if ok else "   " + str(detail)[:3000]))
    if not ok: fails.append(what)


def start(**camera):
    global gui, layout
    i = STORIES.index(STORY); Net.SHIFT = 30000 + 100 * i
    clips.make(); cam = fakecam.Camera(clips.TO, Net.SHIFT + 80, Net.SHIFT + 54, live=clips.TO + "/live.h264", **camera)
    layout = (8, 320, 748, 576, 8, 499, 3)
    cmd = alloc(256); wput(cmd, '0x00000004 %s "" "" 0:3:1:0:0x0a:2' % APP_ID)
    gui = Thread(base + entry, (1, 0, cmd), "first thread")
    check(EXE + " starts", run(gui) == "exec")
    place(4); emit("command(int,int)", 10, 1)
    return cam


press = lambda what, value: emit("command(int,int)", what, value)
status = lambda: dict(json.loads(props.get("status", "{}")), **({"pos": props["pos"]} if "pos" in props else {}))      # the place in a recording comes on its own (view/shell.cpp)
state = lambda *s: lambda: status().get("state") in s
names_ = lambda: [f[0].split("/")[-1] for f in json.loads(props.get("files", "[]"))]
def box(x, y, w, h): press(20, x << 16 | y); press(21, w << 16 | h)
def fits(name):
    """what the decoder was given is, picture by picture, in the recording"""
    p = os.path.join(UNIT, "given.h264"); open(p, "wb").write(b"".join(Decoder.given))
    def sums(f): return [ln.split(",")[-1].strip() for ln in subprocess.run(["ffmpeg", "-v", "error", "-i", f, "-map", "0:v", "-fps_mode", "passthrough", "-f", "framemd5", "-"], capture_output=True, text=True).stdout.splitlines() if ln[:1] not in ("#", "")]
    a, b = sums(os.path.join(clips.TO, name)), sums(p)
    return len(b) > 10 and set(b) <= set(a) and len(b) >= len(Decoder.given) - 1


def live():
    cam = start()
    check("the camera is found and its recordings are listed", until(state(1), 8000) and until(lambda: len(names_()) == 8, 3000) and status()["model"] == 'PRETEND "1"', props)
    check("the firewall is asked for port 80 only so far", set(Net.allowed) <= {80, 8081, 7878}, Net.allowed)
    box(10, 136, 748, 500); press(2, 0)
    check("live", until(state(3), 8000), (status(), the_log()[-1500:])); advance(2000)
    check("drawn in its place, 16 to 9", drawn.get("at") == (10, 1024 - 136 - 40 - 420, 748, 420), drawn.get("at"))
    check("in its own size", drawn[0x1909][:2] == (640, 360) and Decoder.ports[1][12:14] == [640, 368], (drawn[0x1909][:2], Decoder.ports[1]))
    check("whole pictures reach the decoder", fits("live.h264"), len(Decoder.given))
    press(20, 0); press(21, 0); press(4, 0)
    check("stopped", until(state(1), 3000) and until(lambda: Decoder.freed == 1, 3000), (status(), Decoder.freed))
    place(2); advance(200); check("closed, the tile has a name", tiles[-1] == "DR2 Viewer", tiles)
    check("the log has nothing private and no error", "secret" not in the_log() and "ERROR" not in the_log(), re.findall(r".*(?:ERROR|secret).*", the_log()))


def clip():
    start(); until(lambda: len(names_()) == 8, 8000); box(10, 136, 748, 500)
    press(3, names_().index("20261228_100900_F.mp4"))
    check("an MP4 plays", until(lambda: state(4)() and status()["begun"], 8000) and status()["len"] == 8, (status(), the_log()[-1500:])); advance(1500)
    press(6, 5000); advance(1000); check("a jump", 4 <= status()["pos"] <= 6, status())
    press(5, 1); advance(300); at = status()["pos"]; n = len(Decoder.given); advance(1200); check("a pause", status()["pos"] == at and status()["paused"] == 1 and len(Decoder.given) == n, status())
    press(5, 0); check("on to its end", until(state(5), 8000), status())
    check("whole pictures reach the decoder", fits("loop/20261228_100900_F.mp4"), len(Decoder.given))
    press(3, names_().index("20261228_100600_F.ts")); check("H.265 is refused, with the reason", until(state(6), 5000) and "H.265" in status()["note"], status())
    check("no error in the log", "ERROR" not in the_log(), re.findall(r".*ERROR.*", the_log()))


def large():
    """1920 x 1080: too slow in this emulator for its real speed, but each picture is halved right"""
    start(); until(lambda: len(names_()) == 8, 8000); box(10, 136, 748, 500)
    press(3, names_().index("20261228_101500_F.ts"))
    check("a TS plays", until(lambda: 0x1909 in drawn, 20000), (status(), the_log()[-1500:]))
    check("at half its size", drawn[0x1909][:2] == (960, 540) and drawn[0x190A][:2] == (480, 270), (drawn[0x1909], drawn[0x190A]))
    check("neighbours are averaged, brightness and colour", drawn[0x1909][2] == b"\x51" * 4 + bytes(4) and drawn[0x190A][2] == b"\xC0" * 4 + bytes(4), (drawn[0x1909][2], drawn[0x190A][2]))


def numbered():
    """a camera with numbered commands, such as the Philips 106S"""
    Net.AT = "192.168.1.254"; start(style="numbered", many=100)
    check("found and listed", until(state(1), 9000) and until(lambda: len(names_()) == 8, 3000) and status()["model"] == "Pretend-1S" and status()["numbered"] == 1, (status(), names_(), the_log()[-1500:]))
    box(10, 136, 748, 500); press(2, 0)
    check("live", until(state(3), 8000), (status(), the_log()[-1500:])); advance(2000)
    check("whole pictures reach the decoder", fits("live.h264"), len(Decoder.given))
    Decoder.given.clear(); press(3, names_().index("2026_1228_100900_F.mp4"))
    check("a recording plays", until(lambda: state(4)() and status()["begun"], 8000), (status(), the_log()[-1500:])); advance(1500)
    check("its pictures reach the decoder", fits("loop/20261228_100900_F.mp4"), len(Decoder.given))
    check("no error in the log", "ERROR" not in the_log(), re.findall(r".*ERROR.*", the_log()))


def nobody():
    Net.AT = "10.9.8.7"; start(); advance(9000)
    check("no camera: it goes on looking, at the usual places", state(0)() and len(set(Net.tried)) >= 6, (status(), Net.tried))
    press(9, 0x0A090807); check("the typed address is tried, and works", until(state(1), 8000) and status()["ip"] == "10.9.8.7", status())
    check("and is kept", open(real(HOME + "data\\camera.txt")).read() == "10.9.8.7")


def dr2():
    """Volvo's DR2: found on port 7878, listed, a recording plays over RTSP, and the camera is left in its usual mode"""
    import fakedr2
    Net.AT, Net.DR2 = "192.168.42.1", True
    d = fakedr2.Dr2(clips.make() + "/live.h264", 30000 + 100 * STORIES.index(STORY), live=clips.TO + "/live.hevc")
    start()
    check("found and listed", until(state(1), 9000) and until(lambda: len(names_()) == 4, 3000) and status()["dr2"] == 1 and status()["model"] == "DR2-F", (status(), names_(), the_log()[-1500:]))
    check("it said where it is", ("261", "192.168.42.6") in [(str(i), p) for i, p in d.asked], d.asked)
    box(10, 136, 748, 500); press(3, 0)
    check("a recording plays", until(lambda: state(4)() and status()["begun"], 8000), (status(), the_log()[-1500:]))
    check("on to its end", until(state(5), 25000), (status(), the_log()[-1500:]))
    check("whole pictures reach the decoder", fits("live.h264"), len(Decoder.given))
    press(4, 0); check("back in the usual mode after the recording", until(state(1), 3000) and d.mode == "main", d.asked[-6:])
    drawn.clear(); press(2, 0)
    check("live: H.265, decoded on the processor and drawn", until(state(3), 30000) and until(lambda: drawn.get("n", 0) > 10, 40000), (status(), drawn.get("n"), the_log()[-1500:]))
    check("in its own size", "pictures of 640x360, decoded on the processor" in the_log() and drawn.get(0x1909, (640, 360))[:2] == (640, 360), re.findall(r".*live.*", the_log())[:3])
    n = drawn.get("n", 0)      # the emulator decodes slower than the camera sends: it falls behind, and catches up at a key picture
    check("behind the camera: on from the next key picture, and drawn on", until(lambda: "a key picture: on from here" in the_log(), 60000) and until(lambda: drawn.get("n", 0) > n + 10, 20000), re.findall(r".*\[live\].*", the_log())[-4:])
    press(22, 486 << 16 | 573); press(23, 256 << 16 | 144); press(2, 1)      # the rear large, the front small: the same stream
    check("the other lens: a still of the front, drawn small", until(lambda: status().get("lens") == 1 and status().get("still") == 0, 8000) and until(lambda: drawn.get("at") == (486, 1024 - 573 - 144, 256, 144), 20000), (status(), drawn.get("at"), d.asked[-4:]))
    check("and the camera was told, without a new stream", (2049, "preview_rear") in d.asked and d.cam.sessions == 2, (d.asked[-6:], d.cam.sessions))      # one for the recording before, one for live
    press(4, 0); check("live stopped: the camera sends no more", until(state(1), 5000) and not d.rtsp_on, d.asked[-6:])
    check("nothing else was sent", not d.bad, d.bad)
    check("no error in the log", "ERROR" not in the_log(), re.findall(r".*ERROR.*", the_log()))
    d.close()


def refused():
    start(); advance(2500); check("a closed firewall is in the log, by its number", state(0)() and "error 10013" in the_log(), the_log()[-800:])


globals()[STORY]()
if VERBOSE: print(the_log())
sys.stdout.flush(); os._exit(bool(fails))
