#!/usr/bin/env python3
"""Build the Grab utility (CarPlay-binary export) as a USB-installable VBF.

  python build_grab.py car <XX>   build-grab/car/*.vbf; XX = version letters, higher than any installed before

Reuses SensusDoom's ihu/ toolchain, manifest and deploy-vbf. Non-destructive tool."""
import os
import sys
import glob
import shutil
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "ihu"))
import manifest   # noqa: E402
import toolchain  # noqa: E402

SDK = os.path.join(HERE, "ihu", "openihu")
OUT = os.path.join(HERE, "build-grab")
SRC = os.path.join(HERE, "src")
CONF = manifest.read_conf(os.path.join(HERE, "grab.conf"))


def program():
    out = os.path.join(OUT, "ihu")
    os.makedirs(out, exist_ok=True)
    tc = toolchain.Ihu(SDK, out)
    tc.imports("coredll", [os.path.join(SDK, "spec", "coredll.spec"), os.path.join(HERE, "ihu", "coredll.spec")])
    tc.cxx_imports("qt", os.path.join(SRC, "qt.imports"))
    obj = os.path.join(out, "grab.o")
    cmd = tc.cxx + tc.cflags + tc.cxxflags + ["-Wall", "-c", "-o", obj, os.path.join(SRC, "grab.cpp")]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.stderr.strip():
        print(r.stderr.strip())
    if r.returncode:
        sys.exit("compile FAILED")
    return tc.link(CONF["ViewProcess"], [obj], ["coredll", "qt"])


def package():
    exe = program()
    pkg = os.path.join(OUT, "pkg")
    shutil.rmtree(pkg, ignore_errors=True)
    shutil.copytree(os.path.join(HERE, "grabqml"), os.path.join(pkg, "qml"))
    for f in glob.glob(os.path.join(HERE, "assets", "*.png")) + [exe]:
        shutil.copy(f, pkg)
    manifest.write_manifest(CONF, os.path.join(pkg, "ManifestFile.ini"))
    print("package %s" % pkg)
    return pkg


def car(letters):
    pkg = package()
    out = os.path.join(OUT, "car")
    lzss = os.path.join(OUT, "lzss")
    subprocess.check_call(toolchain.zig("cc") + ["-O2", "-w", "-o", lzss, os.path.join(HERE, "tools", "lzss.c")])
    shutil.rmtree(out, ignore_errors=True)
    subprocess.check_call([sys.executable, os.path.join(HERE, "tools", "deploy-vbf.py"), "pack", pkg, out,
                           "--lzss", lzss, "--part", "32218469",
                           "--sw-version", letters, "--app-version", CONF["VersionName"]])


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) == 2 and a[0] == "car":
        car(a[1])
    else:
        sys.exit(__doc__)
