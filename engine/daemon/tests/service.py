# service.py
#
# By Jv3xz0
#
# 03-19-2000

import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import time

binary = os.path.abspath(sys.argv[1])
with open(binary, "rb") as f:
    abi, arch = {183: ("arm64-v8a", "arm64"), 40: ("armeabi-v7a", "arm"), 62: ("x86_64", "x64"), 3: ("x86", "x86"), 243: ("riscv64", "riscv64")}[f.read(20)[18]]
here = os.path.dirname(os.path.abspath(__file__))
project = os.path.abspath(os.path.join(here, "..", "..", ".."))
tmp = tempfile.mkdtemp(prefix="jxsvc.")
mod = tmp + "/mod"
data = tmp + "/data"
stub = tmp + "/stub"
fails = 0
checks = 0


def check(cond, msg):
    global fails, checks
    checks += 1
    if not cond:
        fails += 1
        print("FAIL: " + msg)


def script(path, body):
    with open(path, "w") as f:
        f.write("#!/bin/sh\n" + body)
    os.chmod(path, 0o755)


def waitFor(cond, timeout, step=0.1):
    end = time.time() + timeout
    while time.time() < end:
        try:
            if cond():
                return True
        except Exception:
            pass
        time.sleep(step)
    return False


def ctl(*args):
    return subprocess.run([mod + "/engine/jxdaemon", "--data", data, "ctl"] + list(args), capture_output=True, text=True, timeout=20)


def described(tag):
    with open(mod + "/module.prop", encoding="utf-8") as f:
        return "description=[" + tag + "] Not the best but works best\n" in f.read()


def describedAt(path):
    with open(path + "/module.prop", encoding="utf-8") as f:
        return "description=Not the best but works best\n" in f.read()


def logText():
    try:
        return open(data + "/jx.log").read()
    except OSError:
        return ""


try:
    shutil.copytree(project, mod, ignore=shutil.ignore_patterns("build", "__pycache__", "*.zip", "bin"))
    shutil.copy(binary, mod + "/engine/jxdaemon")
    os.makedirs(stub)
    script(stub + "/getprop", 'case "$1" in\n  sys.boot_completed) echo 1 ;;\n  ro.soc.manufacturer) echo QTI ;;\n  ro.board.platform) echo kalama ;;\n  ro.hardware) echo qcom ;;\nesac\n')
    script(stub + "/sleep", "exec /bin/sleep 0.2\n")
    env = dict(os.environ, PATH=stub + ":" + os.environ["PATH"], JX_DATA=data)

    svc = subprocess.Popen(["sh", mod + "/service.sh"], env=env)
    check(waitFor(lambda: ctl("ping").stdout.strip() == "pong", 20), "service starts the daemon after boot completed")
    check(waitFor(lambda: described("😋 Tweaks applied!"), 20), "running daemon marks module.prop applied")
    check(os.path.exists(data + "/active.conf") and "JXProfiler: profile generated for qualcomm" in logText(), "profiler ran before the daemon")
    check(stat.S_IMODE(os.stat(data).st_mode) == 0o700, "data directory is private")
    pid = json.loads(ctl("status").stdout)["daemon"]["pid"]
    os.kill(pid, 9)
    check(waitFor(lambda: ctl("ping").stdout.strip() == "pong" and json.loads(ctl("status").stdout)["daemon"]["pid"] != pid, 20), "supervisor restarts a crashed daemon")
    check("JXDaemon exited with code 137 (restart 1 of 5)" in logText(), "crash logged as an error")
    second = subprocess.Popen(["sh", mod + "/service.sh"], env=env)
    check(second.wait(timeout=30) == 0, "second service instance exits quietly while one daemon runs")
    check(described("😋 Tweaks applied!"), "second instance keeps the applied mark")
    check(ctl("stop").stdout.strip() == "ok", "stop accepted")
    check(svc.wait(timeout=20) == 0, "supervisor exits after a clean daemon shutdown")
    check(described("❌ Tweaks inactive!"), "stopped daemon marks module.prop inactive")

    svc = subprocess.Popen(["sh", mod + "/service.sh"], env=env)
    check(waitFor(lambda: ctl("ping").stdout.strip() == "pong", 20), "daemon up before uninstall")
    un = subprocess.run(["sh", mod + "/uninstall.sh"], env=env, capture_output=True, text=True, timeout=30)
    check(un.returncode == 0 and not os.path.exists(data), "uninstall stops the daemon and removes its data")
    check(svc.wait(timeout=20) == 0, "supervisor ends after uninstall")

    shutil.rmtree(data, ignore_errors=True)
    script(mod + "/engine/jxdaemon", "exit 1\n")
    svc = subprocess.Popen(["sh", mod + "/service.sh"], env=env)
    check(svc.wait(timeout=40) == 0, "crash loop guard stops the supervisor")
    text = logText()
    check("(restart 5 of 5)" in text and "(restart 6 of 5)" not in text, "exactly five restarts attempted")
    check(described("❌ Tweaks inactive!"), "crash loop leaves module.prop inactive")
    check("JXProfiler: device detection failed" in text, "profiler failure reported")

    api = {"KSU": "true", "API": "34", "ARCH": arch, "JX_DATA": tmp + "/instData", "JX_INSTALLED": tmp + "/installed"}
    inst = tmp + "/inst"
    shutil.copytree(project, inst, ignore=shutil.ignore_patterns("build", "__pycache__", "*.zip", "bin"))
    os.makedirs(inst + "/engine/bin/" + abi)
    shutil.copy(binary, inst + "/engine/bin/" + abi + "/jxdaemon")
    prelude = 'ui_print() { echo "$1"; }; abort() { echo "ABORT $1"; exit 1; }; set_perm() { echo "perm $1 $4"; }; set_perm_recursive() { :; }; MODPATH=%s; '
    def install(**over):
        e = dict(api, **over)
        cmd = prelude % inst + " ".join("%s=%s;" % (k, v) for k, v in e.items()) + " . " + project + "/customize.sh"
        return subprocess.run(["sh", "-c", cmd], capture_output=True, text=True, cwd=tmp)
    r = install(ARCH="mips")
    check(r.returncode == 1 and "Unsupported architecture" in r.stdout, "installer rejects unsupported architecture")
    r = install(API="24")
    check(r.returncode == 1 and "Android 8.0" in r.stdout, "installer rejects old Android")
    os.makedirs(tmp + "/instData", exist_ok=True)
    with open(tmp + "/instData/jx.log", "w") as f:
        f.write("1\tS\tstale entry\n")
    r = install()
    log = open(tmp + "/instData/jx.log").read()
    check("stale entry" not in log and "fresh install V1 complete" in log, "install log replaces stale entries")
    shutil.copytree(project, tmp + "/installed", ignore=shutil.ignore_patterns("build", "__pycache__", "*.zip", "bin"))
    sub = open(tmp + "/installed/module.prop", encoding="utf-8").read().replace("description=", "description=[❌ Tweaks inactive!] ")
    with open(tmp + "/installed/module.prop", "w", encoding="utf-8") as f:
        f.write(sub)
    os.makedirs(inst + "/engine/bin/" + abi, exist_ok=True)
    shutil.copy(binary, inst + "/engine/bin/" + abi + "/jxdaemon")
    check("(update)" in install().stdout, "update detected")
    check(describedAt(tmp + "/installed") and describedAt(inst), "flashing leaves the plain description")
    shutil.rmtree(tmp + "/installed")
    os.makedirs(inst + "/engine/bin/" + abi, exist_ok=True)
    shutil.copy(binary, inst + "/engine/bin/" + abi + "/jxdaemon")
    r = install()
    check(r.returncode == 0 and "KernelSU" in r.stdout and os.path.isfile(inst + "/engine/jxdaemon") and not os.path.exists(inst + "/engine/bin"), "installer selects the matching binary and cleans up")
    shutil.rmtree(inst + "/engine/jxdaemon", ignore_errors=True)
    os.remove(inst + "/engine/jxdaemon")
    r = install()
    check(r.returncode == 1 and "missing" in r.stdout, "installer refuses when the daemon binary is missing")
finally:
    shutil.rmtree(tmp, ignore_errors=True)

print("%d checks, %d failures" % (checks, fails))
sys.exit(1 if fails else 0)
