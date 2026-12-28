#!/usr/bin/env python3
"""Writes ihu/hevc/config.h from the config.h that FFmpeg 7.1.6's configure made for an HEVC decoder alone:

    ./configure --disable-everything --enable-decoder=hevc --disable-programs --disable-doc --disable-avdevice --disable-avformat \
                --disable-swscale --disable-swresample --disable-avfilter --disable-network --disable-pthreads --disable-asm ...
    python tools/make-hevc-config.py path/to/that/config.h

The unit's processor (Cortex-A15: ARMv7 with NEON, Thumb-2) is switched on where __arm__ is defined; on a PC, for the tests, the plain C is
used. Off by choice: unaligned memory accesses, SETEND, position independent code, threads, and whatever the operating system would give."""
import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UNIT = ["ARCH_ARM", "HAVE_ARMV5TE", "HAVE_ARMV6", "HAVE_ARMV6T2", "HAVE_NEON", "HAVE_VFP", "HAVE_VFPV3", "HAVE_VFP_ARGS", "CONFIG_THUMB",
        "HAVE_ARMV5TE_EXTERNAL", "HAVE_ARMV6_EXTERNAL", "HAVE_NEON_EXTERNAL", "HAVE_VFP_EXTERNAL", "HAVE_VFPV3_EXTERNAL",
        "HAVE_ARMV5TE_INLINE", "HAVE_ARMV6_INLINE", "HAVE_ARMV6T2_INLINE", "HAVE_NEON_INLINE", "HAVE_VFP_INLINE", "HAVE_VFPV3_INLINE",
        "HAVE_FAST_CLZ", "HAVE_SIMD_ALIGN_16"]
OFF = ["HAVE_ARMV6T2_EXTERNAL", "HAVE_MEMALIGN",      # ARMV6T2_EXTERNAL: movw/movt with relocations, which the unit cannot load
        "HAVE_POSIX_MEMALIGN", "HAVE_SYSCONF", "HAVE_SYSCTL", "HAVE_ISATTY", "HAVE_UNISTD_H", "HAVE_PTHREADS", "HAVE_THREADS",
       "HAVE_GETAUXVAL", "HAVE_ELF_AUX_INFO", "HAVE_CLOCK_GETTIME", "HAVE_GETTIMEOFDAY", "HAVE_NANOSLEEP", "HAVE_USLEEP", "HAVE_IO_H",
       "HAVE_SETEND", "HAVE_SETEND_EXTERNAL", "HAVE_SETEND_INLINE", "CONFIG_PIC", "HAVE_LIBC_MSVCRT", "HAVE_MMAP", "HAVE_MKSTEMP",
       "HAVE_SYS_TIME_H", "HAVE_SYS_RESOURCE_H", "HAVE_SYS_SELECT_H", "HAVE_SYS_PARAM_H", "HAVE_SYS_MMAN_H", "HAVE_DLFCN_H", "HAVE_TERMIOS_H",
       "HAVE_PTHREAD_CANCEL", "HAVE_W32THREADS", "HAVE_OS2THREADS", "HAVE_STDATOMIC", "HAVE_ARMV8", "HAVE_ARMV8_EXTERNAL", "HAVE_ARMV8_INLINE",
       "CONFIG_MEMORY_POISONING", "HAVE_ALIGNED_MALLOC", "HAVE_ATOMICS_NATIVE", "HAVE_PRCTL",
       "HAVE_PTHREAD_SETNAME_NP", "HAVE_PTHREAD_SET_NAME_NP", "HAVE_SYS_PRCTL_H"]


def main(src):
    out = []
    for line in open(src):
        m = re.match(r"#define (\w+) (\d)\s*$", line)
        if m and m[1] in UNIT: line = "#define %s ON_THE_UNIT\n" % m[1]
        elif m and m[1] in OFF: line = "#define %s 0\n" % m[1]
        elif line.startswith("#define FFMPEG_CONFIGURATION") or line.startswith("#define CC_IDENT") or line.startswith("#define FFMPEG_DATADIR") \
                or line.startswith("#define AVCONV_DATADIR") or line.startswith("#define CONFIG_THIS_YEAR"):
            line = line.split()[0] + " " + line.split()[1] + ' ""\n' if "YEAR" not in line else "#define CONFIG_THIS_YEAR 2026\n"
        out.append(line)
    head = ("/* config.h - written by tools/make-hevc-config.py from FFmpeg 7.1.6's configure, for its HEVC decoder alone */\n"
            "#ifndef FFMPEG_CONFIG_H\n#define FFMPEG_CONFIG_H\n#ifdef __arm__\n#define ON_THE_UNIT 1\n#else\n#define ON_THE_UNIT 0\n#endif\n")
    body = "".join(out).replace("#ifndef FFMPEG_CONFIG_H\n#define FFMPEG_CONFIG_H\n", "", 1)
    to = os.path.join(HERE, "ihu", "hevc", "config.h")
    os.makedirs(os.path.dirname(to), exist_ok=True)
    open(to, "w", newline="\n").write(head + body)
    print("wrote", to)


if __name__ == "__main__":
    main(sys.argv[1])
