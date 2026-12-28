#!/usr/bin/env python3
"""Dashcam - builds the app.

  python build.py                       build/pkg: the app folder as it sits on the unit
  python build.py usb <XX> [part]       the same, then build/usb: the VBF for a USB stick. XX: two capital letters, higher than any that
                                        were installed before. part: the 8-digit part number it rides on

Needs `pip install ziglang pillow`. From CarPlay Core's build.py."""
import glob
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "ihu"))
sys.path.insert(0, os.path.join(HERE, "ihu", "hevc"))
import manifest  # noqa: E402
import sources as hevc  # noqa: E402
import toolchain  # noqa: E402

SDK, OUT = os.path.join(HERE, "ihu", "openihu"), os.path.join(HERE, "build")


def compile_all(jobs):
    """(command, source, object), several at a time"""
    def one(job):
        cmd, src, obj = job
        r = subprocess.run(cmd + ["-c", "-o", obj, src], capture_output=True, text=True)
        return r.returncode, r.stderr.strip()
    with ThreadPoolExecutor(os.cpu_count() or 4) as pool: done = list(pool.map(one, jobs))
    for _, said in done:
        if said: print(said)
    if any(bad for bad, _ in done): sys.exit("FAILED")
    return [obj for _, _, obj in jobs]


def program(conf):
    tc = toolchain.Ihu(SDK, OUT)
    tc.imports("coredll", [os.path.join(SDK, "spec", "coredll.spec"), os.path.join(HERE, "core", "coredll_more.spec")])
    tc.cxx_imports("qt", os.path.join(HERE, "view", "qt.imports"))
    flags = tc.cflags + ["-Wall", "-Wextra", "-Wframe-larger-than=3900", "-I" + os.path.join(HERE, "ihu", "libc"), "-I" + os.path.join(HERE, "core"), "-I" + hevc.HERE, "-ffile-prefix-map=%s=." % HERE,
                         '-DAPP_VERSION="%s"' % conf["VersionName"], '-DAPP_NAME="%s"' % conf["ApplicationName"]]
    objdir = os.path.join(OUT, "obj")
    shutil.rmtree(objdir, ignore_errors=True)
    os.makedirs(objdir)
    jobs = []
    for src in sorted(glob.glob(HERE + "/core/*.c") + glob.glob(HERE + "/view/*.cpp")):
        name = os.path.basename(src)
        cmd = tc.cxx + flags + tc.cxxflags if src.endswith("pp") else tc.cc + flags + (["-mfpu=neon"] if name == "convert.c" else [])      # it alone uses the vector unit
        jobs.append((cmd, src, os.path.join(objdir, name + ".o")))
    objs = compile_all(jobs)
    # FFmpeg's HEVC decoder for the DR2's live picture (ihu/hevc): kept between builds, made again when a file of it changes
    ffdir = os.path.join(OUT, "ffmpeg")
    os.makedirs(ffdir, exist_ok=True)
    ff = tc.cc + tc.cflags + ["-mfpu=neon", "-ffile-prefix-map=%s=." % HERE] + hevc.FLAGS + hevc.include()
    newest = max(os.path.getmtime(f) for f in glob.glob(hevc.HERE + "/**/*.h", recursive=True) + [os.path.join(hevc.HERE, "sources.py")])
    ffjobs, ffobjs = [], []
    for src in hevc.sources(True):
        o = os.path.join(ffdir, hevc.object_name(src))
        ffobjs.append(o)
        if not os.path.isfile(o) or os.path.getmtime(o) < max(newest, os.path.getmtime(src)): ffjobs.append((ff + hevc.extra(src), src, o))
    if ffjobs: print("FFmpeg: %d files" % len(ffjobs)); compile_all(ffjobs)
    return tc.link(conf["ViewProcess"], objs + ffobjs, ["coredll", "qt"])


def icon(picture, side, share):
    """share: how much of the canvas it takes"""
    inner = round(side * share)
    canvas = Image.new("RGBA", (side, side))
    canvas.paste(picture.resize((inner, inner), Image.LANCZOS), ((side - inner) // 2,) * 2)
    return canvas


def package(conf):
    exe, pkg = program(conf), os.path.join(OUT, "pkg")
    shutil.rmtree(pkg, ignore_errors=True)
    shutil.copytree(os.path.join(HERE, "qml"), os.path.join(pkg, "qml"))
    picture = Image.open(os.path.join(HERE, "icon.png")).convert("RGBA")
    for name, side, share in (("app_pane", 84, 0.68), ("icon", 84, 0.68), ("mini", 80, 0.8), ("tile_icon", 176, 0.8)):
        icon(picture, side, share).save(os.path.join(pkg, name + ".png"))
    shutil.copy(exe, pkg)
    os.makedirs(os.path.join(pkg, "licenses"))
    for source, name in ((os.path.join(HERE, "LICENSE"), "GPL-2.0.txt"), (os.path.join(SDK, "LICENSE"), "openihu.txt"), (os.path.join(HERE, "NOTICE.txt"), "NOTICE.txt"),
                         (os.path.join(HERE, "third_party", "ffmpeg", "COPYING.LGPLv2.1"), "FFmpeg-LGPL-2.1.txt")):
        shutil.copy(source, os.path.join(pkg, "licenses", name))
    manifest.write_manifest(conf, os.path.join(pkg, "ManifestFile.ini"))
    print("package folder %s (%d kB)" % (pkg, sum(os.path.getsize(f) for f in glob.glob(pkg + "/**/*.*", recursive=True)) // 1024))
    return pkg


def main():
    a = sys.argv[1:]
    if a and not re.fullmatch(r"usb [A-Z]{2}( \d{8})?", " ".join(a)): sys.exit(__doc__)
    conf = manifest.read_conf(os.path.join(HERE, "app.conf"))
    pkg = package(conf)
    if a:
        to = os.path.join(OUT, "usb")
        shutil.rmtree(to, ignore_errors=True)
        subprocess.check_call([sys.executable, os.path.join(HERE, "ihu", "vbf.py"), "pack", pkg, to, "--sw-version", a[1], "--app-version", conf["VersionName"], *(["--part", a[2]] if a[2:] else [])])


if __name__ == "__main__":
    main()
