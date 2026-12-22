# package.py
#
# By Jv3xz0
#
# 03-19-2000

import os
import platform
import shutil
import subprocess
import sys
import tempfile
import zipfile

here = os.path.dirname(os.path.abspath(__file__))
project = os.path.abspath(os.path.join(here, "..", "..", ".."))
tmp = tempfile.mkdtemp(prefix="jxpkg.")
version = [l.split("=", 1)[1].strip() for l in open(project + "/module.prop") if l.startswith("version=")][0]
zipName = "JXTweaks-" + version + ".zip"
fails = 0
checks = 0


def check(cond, msg):
    global fails, checks
    checks += 1
    if not cond:
        fails += 1
        print("FAIL: " + msg)


def script(path, body):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write("#!/bin/sh\n" + body)
    os.chmod(path, 0o755)


def copy(name):
    dst = tmp + "/" + name
    shutil.copytree(project, dst, ignore=shutil.ignore_patterns("build", "__pycache__", "*.zip", "bin", ".git"))
    return dst


def build(proj, *args, **env):
    base = dict(os.environ, ANDROID_NDK_HOME="", ANDROID_NDK_ROOT="")
    base.update(env)
    return subprocess.run(["sh", proj + "/engine/build.sh"] + list(args), capture_output=True, text=True, env=base, cwd=tmp, timeout=300)


def install(inst, arch):
    prelude = 'ui_print() { echo "$1"; }; abort() { echo "ABORT $1"; exit 1; }; set_perm() { :; }; set_perm_recursive() { :; }; MODPATH=%s; KSU=true; API=34; ARCH=%s; JX_DATA=%s; JX_INSTALLED=%s; ' % (inst, arch, tmp + "/instData", tmp + "/installed")
    return subprocess.run(["sh", "-c", prelude + ". " + project + "/customize.sh"], capture_output=True, text=True, cwd=tmp)


try:
    tag = "linux-x86_64" if platform.system() == "Linux" else "darwin-x86_64"
    ndk = tmp + "/ndk"
    tools = ndk + "/toolchains/llvm/prebuilt/" + tag + "/bin"
    for name in ("aarch64-linux-android24-clang", "armv7a-linux-androideabi24-clang"):
        script(tools + "/" + name, "exit 0\n")
    stub = tmp + "/stub"
    script(stub + "/cargo", r'''out=$CARGO_TARGET_DIR; t=aarch64-linux-android
while [ $# -gt 0 ]; do [ "$1" = --target ] && { t=$2; out=$out/$2; }; shift; done
[ "$t" = "$FAIL_TRIPLE" ] && exit 1
case $t in
  aarch64-*) c=002; m=267 ;;
  armv7-*) c=001; m=050 ;;
  i686-*) c=001; m=003 ;;
  x86_64-*) c=002; m=076 ;;
  riscv64-*) c=002; m=363 ;;
esac
mkdir -p "$out/release"
printf "\\177ELF\\$c\\001\\001\\000\\000\\000\\000\\000\\000\\000\\000\\000\\003\\000\\$m\\000" > "$out/release/jxdaemon"
''')
    script(stub + "/rustc", r'''case "$*" in
  -vV) echo "host: aarch64-linux-android" ;;
  --print*) case " $STD_TRIPLES " in *" $4 "*) echo "$STUB_LIB" ;; *) echo /none ;; esac ;;
esac
''')
    os.makedirs(tmp + "/lib")
    open(tmp + "/lib/libstd-0.rlib", "w").close()
    script(stub + "/getprop", '[ "$1" = ro.product.cpu.abilist ] && echo "$ABILIST"\n')
    os.environ.update(STUB_LIB=tmp + "/lib", STD_TRIPLES="", FAIL_TRIPLE="", ABILIST="")
    os.environ["PATH"] = stub + ":" + os.environ["PATH"]
    os.environ.pop("CARGO_TARGET_DIR", None)

    a = copy("a")
    with open(a + "/banner.png", "wb") as f:
        f.write(b"png")
    r = build(a, "package")
    check(r.returncode == 1 and "no daemon binary" in r.stderr, "package refuses to run without a daemon binary")
    r = build(a, "daemon")
    check(r.returncode == 1 and "ANDROID_NDK_HOME" in r.stderr, "daemon target explains the missing NDK")
    r = build(a, "bogus")
    check(r.returncode == 2 and "usage" in r.stderr, "usage shown for unknown target")

    r = build(a, "package", ANDROID_NDK_HOME=ndk)
    out = a + "/" + zipName
    check(r.returncode == 0 and os.path.isfile(out), "package builds both ABIs and creates the zip: " + r.stderr)
    names = zipfile.ZipFile(out).namelist()
    required = ["module.prop", "customize.sh", "service.sh", "uninstall.sh", "LICENSE", "META-INF/com/google/android/update-binary",
                "META-INF/com/google/android/updater-script", "webroot/index.html", "webroot/style.css", "webroot/app.js",
                "engine/jxprofiler/jxprofiler.sh", "engine/profiles/common.conf", "engine/profiles/mediatek.conf",
                "engine/profiles/unisoc.conf", "engine/bin/arm64-v8a/jxdaemon", "engine/bin/armeabi-v7a/jxdaemon"]
    check("banner.png" in names, "banner is packaged when present")
    check(all(n in names for n in required), "flashable zip has every runtime file: " + str([n for n in required if n not in names]))
    bad = [n for n in names if n.endswith((".c", ".h", ".rs", ".py", ".js") ) and not n.startswith("webroot/")]
    bad += [n for n in names if n.startswith(("engine/daemon", ".github")) or n.endswith(("Makefile", "build.sh", "README.md"))]
    check(not bad, "no source, tests or build files inside the zip: " + str(bad))

    inst = tmp + "/inst"
    subprocess.run(["unzip", "-q", out, "-d", inst], check=True)
    r = install(inst, "arm64")
    check(r.returncode == 0 and os.path.isfile(inst + "/engine/jxdaemon") and not os.path.exists(inst + "/engine/bin"), "installer keeps only the daemon for this ABI")
    def machine(path):
        with open(path, "rb") as f:
            return f.read(20)[18]

    d = copy("d")
    r = build(d, "native")
    check(r.returncode == 0 and "built: arm64-v8a\n" in r.stdout and "skipped: armeabi-v7a riscv64 x86 x86_64" in r.stdout, "only the host ABI without cross std: " + r.stdout + r.stderr)
    everyStd = "armv7-linux-androideabi i686-linux-android x86_64-linux-android"
    r = build(d, "native", STD_TRIPLES=everyStd, FAIL_TRIPLE="i686-linux-android")
    check(r.returncode == 0 and "built: arm64-v8a armeabi-v7a x86_64\n" in r.stdout and "failed: x86\n" in r.stdout, "one failed ABI does not stop the rest: " + r.stdout + r.stderr)
    check(not os.path.exists(d + "/engine/bin/x86"), "failed ABI leaves no binary")
    r = build(d, "native", FAIL_TRIPLE="aarch64-linux-android", STD_TRIPLES=everyStd)
    check(r.returncode == 1 and not os.path.exists(d + "/engine/bin/arm64-v8a"), "host compile failure is an error, no stale binary")
    r = build(d, "native", PATH="/usr/bin:/bin")
    check(r.returncode == 1 and "cargo not found" in r.stderr, "native build explains a missing cargo")
    build(d, "native", STD_TRIPLES=everyStd)
    check(r.returncode == 1 and "cargo not found" in r.stderr, "native build explains a missing cargo")
    r = build(d, "package")
    names = zipfile.ZipFile(d + "/" + zipName).namelist()
    check(r.returncode == 0 and sorted(n for n in names if n.startswith("engine/bin/")) == ["engine/bin/%s/jxdaemon" % a for a in ("arm64-v8a", "armeabi-v7a", "x86", "x86_64")], "package holds exactly the built ABIs")
    for n, (abis, arch, want) in enumerate((("x86_64,x86,arm64-v8a", "x64", 62), ("x86,armeabi-v7a", "x86", 3), ("", "arm", 40), ("riscv64,arm64-v8a", "riscv64", 183))):
        dst = tmp + "/abi%d" % n
        subprocess.run(["unzip", "-q", d + "/" + zipName, "-d", dst], check=True)
        os.environ["ABILIST"] = abis
        r = install(dst, arch)
        check(r.returncode == 0 and machine(dst + "/engine/jxdaemon") == want, "installer picks by ABI order for '%s': %s" % (abis or arch, r.stdout))
    os.environ["ABILIST"] = "riscv64"
    bad = tmp + "/bad"
    subprocess.run(["unzip", "-q", d + "/" + zipName, "-d", bad], check=True)
    r = install(bad, "riscv64")
    check(r.returncode == 1 and "missing" in r.stdout, "installer refuses an ABI that was not built")
    os.makedirs(bad + "/engine/bin/riscv64")
    shutil.copy(bad + "/engine/bin/x86/jxdaemon", bad + "/engine/bin/riscv64/jxdaemon")
    r = install(bad, "riscv64")
    check(r.returncode == 1 and "No JXDaemon binary" in r.stdout, "installer refuses a mislabeled binary")
    os.makedirs(d + "/engine/bin/riscv64")
    shutil.copy(d + "/engine/bin/x86/jxdaemon", d + "/engine/bin/riscv64/jxdaemon")
    r = build(d, "package")
    check(r.returncode == 1 and "not a riscv64 ELF" in r.stderr, "package refuses a mislabeled binary")
    check(r.returncode == 1 and "missing" in r.stdout, "installer refuses an ABI that was not built")
finally:
    shutil.rmtree(tmp, ignore_errors=True)

print("%d checks, %d failures" % (checks, fails))
sys.exit(1 if fails else 0)
