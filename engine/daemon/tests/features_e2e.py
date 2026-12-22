# features_e2e.py
#
# By Jv3xz0
#
# Full-process test of downscaling and refresh lock: real daemon binary, real sockets, real
# games.conf, SIMULATED GameManager, display and settings (fakegame.sh, fakedisplay.sh).
# Results prove daemon behaviour only, never behaviour on a physical device.

import json
import os
import signal
import subprocess
import sys
import tempfile
import time

binary = os.path.abspath(sys.argv[1])
here = os.path.dirname(os.path.abspath(__file__))
tmp = tempfile.mkdtemp(prefix="jxfeat.")
os.chmod(tmp, 0o755)
root, data, gm, rf, bindir = tmp + "/root", tmp + "/data", tmp + "/gm", tmp + "/rf", tmp + "/bin"
fails = checks = 0
pkg = "com.example.game"
minFreq = "/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq"


def check(cond, msg):
    global fails, checks
    checks += 1
    if not cond:
        fails += 1
        print("FAIL: " + msg)


import fixture as fx

fx.init(root, data)
put, get = fx.put, fx.get

os.makedirs(bindir)
for n in ("cmd", "am"):
    subprocess.run(["cp", here + "/fakegame.sh", bindir + "/" + n], check=True)
for n in ("settings", "dumpsys"):
    subprocess.run(["cp", here + "/fakedisplay.sh", bindir + "/" + n], check=True)
os.makedirs(gm)
os.makedirs(rf)
env = dict(os.environ, PATH=bindir + ":" + os.environ["PATH"], GM_DIR=gm, GM_VER="set14", RF_DIR=rf, RF_MODEL="multi")


def run(*args):
    return subprocess.run([binary, "--root", root, "--data", data] + list(args), capture_output=True, text=True, timeout=30, env=env)


def start():
    return subprocess.Popen([binary, "--root", root, "--data", data, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)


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


def sockUp():
    return os.path.exists(data + "/jxd.sock") and run("ctl", "ping").stdout.strip() == "pong"


def status():
    return json.loads(run("ctl", "status").stdout)


def logText():
    return run("log", "400").stdout


def scale():
    p = gm + "/state/" + pkg
    return open(p).read() if os.path.exists(p) else ""


def rfSet(k):
    p = rf + "/s/" + k
    return open(p).read().strip() if os.path.exists(p) else "null"


def stops():
    p = gm + "/stopped.log"
    return open(p).read().count(pkg) if os.path.exists(p) else 0


def gameIn(pid):
    put("/dev/cpuset/top-app/cgroup.procs", "%d\n" % pid)
    put("/proc/%d/cmdline" % pid, pkg)
    put("/proc/%d/oom_score_adj" % pid, "0")
    os.chown(root + "/proc/%d" % pid, 10123, 10123)


def gameOut():
    put("/dev/cpuset/top-app/cgroup.procs", "")


def recFiles():
    return [os.path.exists(data + "/downscale.applied"), os.path.exists(data + "/refresh.applied")]


def stopDaemon(d):
    run("ctl", "stop")
    try:
        d.wait(timeout=10)
    except subprocess.TimeoutExpired:
        d.kill()
        d.wait()


try:
    fx.build("qualcomm")
    os.makedirs(data, exist_ok=True)
    with open(data + "/active.conf", "w") as f:
        f.write("family=qualcomm\ntweak.cpuFloor=1\ntweak.gpuFloor=1\ntweak.topUclamp=1\nverify.allowUnverified=1\n"
                "timing.warmupSec=1\ntiming.windowSec=3\ntiming.maxBaselineSec=2\ntiming.sampleMs=300\ntiming.idleMs=500\ntiming.exitVerifySec=3\ntiming.exitChecks=3\n")
    put("/props/sys.boot_completed", "1")
    gameOut()

    # backward compatibility: a V1.1 games.conf
    with open(data + "/games.conf", "w") as f:
        f.write("com.old.one 1 0 balanced\ncom.old.two 0 1 performance 1\n")
    d = start()
    check(waitFor(sockUp, 10), "daemon starts with a V1.1 games.conf")
    g = json.loads(run("ctl", "games").stdout)["games"]
    check(g == [{"package": "com.old.one", "tweaks": True, "dnd": False, "profile": "balanced", "thermal": False},
                {"package": "com.old.two", "tweaks": False, "dnd": True, "profile": "performance", "thermal": True}], "V1.1 games listed unchanged, downscale and refresh off by default")
    check(open(data + "/games.conf").read() == "com.old.one 1 0 balanced\ncom.old.two 0 1 performance 1\n", "V1.1 file not rewritten")
    run("ctl", "set", "com.old.one", "0", "0", "balanced")
    run("ctl", "set", "com.old.two", "0", "0", "performance", "0")
    check(open(data + "/games.conf").read() == "", "V1.1 style set still removes empty entries")

    s = status()
    check(s["downscale"]["available"] is True and s["downscale"]["min"] == 30 and s["downscale"]["max"] == 90, "status reports downscale support and range")
    check(s["refresh"]["available"] is True and s["refresh"]["rates"] == [60, 90, 120], "status reports only the panel's refresh rates")

    # validation over ipc
    valid = [10, 20, 30, 40, 50, 60, 70, 80, 90, 100]
    check(all(run("ctl", "set", pkg, "0", "0", "balanced", "0", str(v), "0").stdout.strip() == "ok" for v in valid), "all 10 slider values accepted")
    bad = [1, 5, 9, 11, 15, 23, 67, 95, 101, 105, 150, -5]
    check(all(run("ctl", "set", pkg, "0", "0", "balanced", "0", str(v), "0").stdout.startswith("error") for v in bad), "arbitrary values like 0.23 and 0.67 rejected")
    check(run("ctl", "set", pkg, "0", "0", "balanced", "0", "50", "144").stdout.startswith("error: unsupported refresh rate"), "unsupported refresh rate rejected")
    check(run("ctl", "set", pkg, "0", "0", "balanced", "0", "50", "30").stdout.startswith("error: unsupported refresh rate"), "30 Hz rejected on a 60/90/120 panel")
    g = json.loads(run("ctl", "games").stdout)["games"]
    check(g[0]["downscale"] == 100, "last valid value kept after rejected ones")

    # independent of Apply Tweaks
    check(run("ctl", "set", pkg, "0", "0", "balanced", "0", "50", "90").stdout.strip() == "ok", "enable downscale 0.50 and lock 90 Hz, tweaks off")
    check(open(data + "/games.conf").read().strip() == pkg + " 0 0 balanced 0 50 90", "persisted in games.conf")
    g = json.loads(run("ctl", "games").stdout)["games"]
    check(g == [{"package": pkg, "tweaks": False, "dnd": False, "profile": "balanced", "thermal": False, "downscale": 50, "refresh": 90}], "games list carries both features")
    check(scale() == "" and rfSet("peak_refresh_rate") == "null", "nothing applied before the game starts")

    gameIn(4242)
    check(waitFor(lambda: scale() == "0.5" and rfSet("peak_refresh_rate") == "90.0", 15), "game detected: scale 0.5 and 90 Hz applied")
    check(waitFor(lambda: stops() == 1, 5), "game stopped once to load the new scale")
    check(get(minFreq) == "600000", "no tweak was applied: downscale and refresh are independent of Apply Tweaks")
    s = status()
    check(s["game"]["state"] == "idle", "no tweak session started")
    check(s["downscale"]["state"] == "armed" and s["downscale"]["percent"] == 50, "status: downscale armed")
    check(s["refresh"]["state"] == "active" and s["refresh"]["hz"] == 90, "status: refresh active")
    check(recFiles() == [True, True], "recovery records exist while applied")
    check(waitFor(lambda: status()["refresh"]["effective"] == "confirmed", 10), "display confirmed 90 Hz")

    # user relaunches the game
    gameIn(4343)
    check(waitFor(lambda: status()["downscale"]["state"] == "running", 10), "relaunch recognised, scale in effect")
    check(stops() == 1, "no second stop")

    # slider change while running
    check(run("ctl", "set", pkg, "0", "0", "balanced", "0", "70", "120").stdout.strip() == "ok", "change slider and rate while running")
    check(scale() == "0.7" and rfSet("peak_refresh_rate") == "120.0" and rfSet("min_refresh_rate") == "120.0", "new values applied at once and verified")
    check(stops() == 2, "game stopped so the new scale loads")
    gameIn(4444)
    check(waitFor(lambda: status()["downscale"]["state"] == "running", 10), "relaunched with the new scale")

    # exit
    gameOut()
    check(waitFor(lambda: scale() == "" and rfSet("peak_refresh_rate") == "null" and rfSet("min_refresh_rate") == "null", 20), "game exit restores 1.00x and original refresh settings")
    check(recFiles() == [False, False], "records removed")
    check(stops() == 2, "restoring on exit never stops the game")
    check(waitFor(lambda: status()["downscale"]["state"] == "idle" and status()["refresh"]["state"] == "idle", 5), "state back to idle")

    # crash mid-session, then recovery on restart
    run("ctl", "set", pkg, "0", "0", "balanced", "0", "60", "90")
    gameIn(5000)
    check(waitFor(lambda: scale() == "0.6" and rfSet("peak_refresh_rate") == "90.0", 15), "second session applies again")
    d.send_signal(signal.SIGKILL)
    d.wait()
    check(scale() == "0.6" and rfSet("peak_refresh_rate") == "90.0" and recFiles() == [True, True], "crash leaves values and records (as expected)")
    gameOut()
    try:
        os.unlink(data + "/jxd.sock")
    except OSError:
        pass
    d = start()
    check(waitFor(sockUp, 10), "daemon restarts")
    check(waitFor(lambda: scale() == "" and rfSet("peak_refresh_rate") == "null", 10), "recovery restores 1.00x and refresh settings")
    check(recFiles() == [False, False], "records cleared after recovery")
    t = logText()
    check("downscale recovery" in t and "refresh recovery" in t, "recovery logged")

    # clean shutdown restores
    gameIn(6000)
    check(waitFor(lambda: scale() == "0.6" and rfSet("peak_refresh_rate") == "90.0", 15), "third session applies")
    stopDaemon(d)
    check(scale() == "" and rfSet("peak_refresh_rate") == "null" and recFiles() == [False, False], "daemon stop restores 1.00x and refresh settings")
    gameOut()

    # CLI recover after a lost daemon
    with open(gm + "/state/" + pkg, "w") as f:
        f.write("0.6")
    with open(data + "/downscale.applied", "w") as f:
        f.write(pkg + " 60 0\n")
    out = run("recover").stdout
    check("downscaleRestored=1" in out and "refreshRestored=0" in out and scale() == "", "recover command restores a stranded scale")

    # value the device cannot take: failure is reported, game untouched, no loop
    try:
        os.unlink(data + "/jxd.sock")
    except OSError:
        pass
    d = start()
    check(waitFor(sockUp, 10), "daemon restarts again")
    run("ctl", "set", pkg, "0", "0", "balanced", "0", "10", "0")
    before = stops()
    gameIn(7000)
    check(waitFor(lambda: status()["downscale"]["state"] == "failed", 10), "0.10 is reported as failed on this device")
    check("not accepted by this device" in status()["downscale"]["reason"], "reason shown to the user")
    time.sleep(3)
    check(stops() == before and scale() == "", "game not stopped, nothing applied, no retry loop")
    gameOut()
    stopDaemon(d)

    # unsupported device: GameManager missing, display single rate
    env["GM_VER"] = "none"
    env["RF_MODEL"] = "single"
    try:
        os.unlink(data + "/jxd.sock")
    except OSError:
        pass
    d = start()
    check(waitFor(sockUp, 10), "daemon starts on an unsupported device")
    s = status()
    check(s["downscale"]["available"] is False and s["refresh"]["available"] is False and s["refresh"]["rates"] == [60], "both features report unsupported honestly")
    check(run("ctl", "set", pkg, "0", "0", "balanced", "0", "50", "90").stdout.startswith("error: unsupported refresh rate"), "refresh lock refused when the panel has one rate")
    run("ctl", "set", pkg, "0", "0", "balanced", "0", "50", "0")
    before = stops()
    gameIn(8000)
    check(waitFor(lambda: status()["downscale"]["state"] == "failed", 10), "downscale failure reported")
    time.sleep(2)
    check(stops() == before and scale() == "", "unsupported device: game untouched")
    gameOut()
    stopDaemon(d)
finally:
    import shutil
    shutil.rmtree(tmp, ignore_errors=True)

print("%d checks, %d failures (simulated GameManager, display and settings)" % (checks, fails))
sys.exit(1 if fails else 0)
