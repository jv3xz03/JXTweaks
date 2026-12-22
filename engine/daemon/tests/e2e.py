# e2e.py
#
# By Jv3xz0
#
# 03-19-2000

import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

binary = os.path.abspath(sys.argv[1])
here = os.path.dirname(os.path.abspath(__file__))
tmp = tempfile.mkdtemp(prefix="jxe2e.")
os.chmod(tmp, 0o755)
root = tmp + "/root"
data = tmp + "/data"
fails = 0
checks = 0
minFreq = "/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq"


def check(cond, msg):
    global fails, checks
    checks += 1
    if not cond:
        fails += 1
        print("FAIL: " + msg)


import fixture as fx

fx.init(root, data)
put = fx.put
get = fx.get


def fixture():
    fx.build("qualcomm")
    os.makedirs(data, exist_ok=True)
    with open(data + "/active.conf", "w") as f:
        f.write("family=qualcomm\ntweak.cpuFloor=1\ntweak.gpuFloor=1\ntweak.topUclamp=1\nverify.allowUnverified=1\ncleanup=1\n"
                "timing.warmupSec=1\ntiming.windowSec=3\ntiming.maxBaselineSec=2\ntiming.sampleMs=300\ntiming.idleMs=500\ntiming.exitVerifySec=3\ntiming.exitChecks=3\n")


def gameIn():
    put("/dev/cpuset/top-app/cgroup.procs", "4242\n")
    put("/proc/4242/cmdline", "com.example.game")
    put("/proc/4242/oom_score_adj", "0")
    os.chown(root + "/proc/4242", 10123, 10123)


def gameOut():
    put("/dev/cpuset/top-app/cgroup.procs", "")


def run(*args):
    return subprocess.run([binary, "--root", root, "--data", data] + list(args), capture_output=True, text=True, timeout=30)


def start():
    p = subprocess.Popen([binary, "--root", root, "--data", data, "run"], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return p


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
    return run("log", "300").stdout


try:
    fixture()
    out = run("detect").stdout
    check("socVendor=qualcomm" in out and "cap.cpuFloor=1" in out and "cluster.7=prime" in out, "detect output reports soc, caps and clusters")
    check("cap.frameSource=0" in out, "detect honestly reports missing frame source in sandbox")
    os.remove(root + "/dev/cpuctl/top-app/cpu.uclamp.min")
    check("cap.topUclamp=0" in run("detect").stdout, "absent node reports unsupported")
    put("/dev/cpuctl/top-app/cpu.uclamp.min", "0.00")

    put("/props/sys.boot_completed", "0")
    p = start()
    check(p.wait(timeout=10) == 4, "daemon refuses to start before boot completion")
    put("/props/sys.boot_completed", "1")

    gameOut()
    d = start()
    check(waitFor(sockUp, 10), "daemon socket comes up")
    mode = os.stat(data + "/jxd.sock").st_mode & 0o777
    check(mode == 0o600, "socket mode is 0600 (got %o)" % mode)
    d2 = start()
    check(d2.wait(timeout=10) == 3, "second instance exits with duplicate code")
    s = status()
    check(s["running"] is True and s["device"]["socVendor"] == "qualcomm" and s["device"]["gpuName"] == "Adreno740", "status device block")
    check(len(s["cpu"]["clusters"]) == 3 and len(s["cpu"]["cores"]) == 8, "status cpu topology")
    check(s["cpu"]["clusters"][2]["role"] == "prime" and s["tweaks"]["applied"] is False and s["game"]["state"] == "idle", "idle state without game")
    check(s["daemon"]["frameData"] is False and s["daemon"]["pressureData"] is True and s["daemon"]["unverifiedMode"] is True, "capability flags honest")
    a = s["analysis"]
    check(a["measured"] is False and a["interference"]["irqPerSec"] is None and a["interference"]["irqSkew"] is None, "no window reports null, not zero")
    check(run("ctl", "set", "com.example.game", "1", "0", "balanced").stdout.strip() == "ok", "set game")
    check(run("ctl", "set", "bad name", "1", "0").stdout.startswith("error"), "invalid package rejected over ipc")
    g = json.loads(run("ctl", "games").stdout)
    check(g["games"] == [{"package": "com.example.game", "tweaks": True, "dnd": False, "profile": "balanced", "thermal": False}], "games list")
    check(open(data + "/games.conf").read().strip() == "com.example.game 1 0 balanced", "games persisted atomically")
    check(get(minFreq) == "600000", "no tweaks before a game is detected")

    gameIn()
    check(waitFor(lambda: get(minFreq) != "600000", 20), "tweaks applied after game detected")
    s = status()
    check(s["game"]["state"] == "steady" and s["game"]["verification"] == "unverified" and s["tweaks"]["applied"] is True, "status shows applied tweaks")
    check(s["profile"]["active"] == "balanced" and s["game"]["package"] == "com.example.game", "status shows profile and game")
    check(any(x["name"] == "cpuFloor" for x in s["tweaks"]["groups"]), "status lists applied groups")
    for profile in ("performance", "balanced"):
        run("ctl", "set", "com.example.game", "1", "0", profile)
        check(waitFor(lambda: status()["profile"]["active"] == profile, 10), "reapplied " + profile)
    check(logText().count("memory sufficient") == 1, "launch cleanup runs once per game session")
    check(os.path.exists(data + "/journal"), "journal written while tweaks applied")
    if shutil.which("node"):
        with open(tmp + "/status.json", "w") as f:
            f.write(run("ctl", "status").stdout)
        with open(tmp + "/log.txt", "w") as f:
            f.write(logText())
        nodeRun = subprocess.run(["node", here + "/webui.js", tmp + "/status.json", tmp + "/log.txt"], capture_output=True, text=True)
        check(nodeRun.returncode == 0, "WebUI renders real daemon output: " + nodeRun.stdout[-200:] + nodeRun.stderr[-400:])
        print("webui: " + nodeRun.stdout.strip())
    else:
        print("webui test skipped: node not found")
    applied = get(minFreq)

    os.kill(d.pid, signal.SIGKILL)
    d.wait()
    check(get(minFreq) == applied and os.path.exists(data + "/journal"), "values and journal survive a daemon crash")
    gameOut()
    try:
        os.unlink(data + "/jxd.sock")
    except OSError:
        pass
    d = start()
    check(waitFor(sockUp, 10), "daemon restarts after crash")
    check(waitFor(lambda: get(minFreq) == "600000" and not os.path.exists(data + "/journal"), 5), "crash recovery restores original values")
    check("journal recovery" in logText(), "recovery logged")

    gameIn()
    check(waitFor(lambda: get(minFreq) != "600000", 20), "tweaks applied again")
    gameOut()
    check(waitFor(lambda: get(minFreq) == "600000", 15), "restored when game leaves foreground")
    check(waitFor(lambda: status()["tweaks"]["applied"] is False, 5), "status reflects restoration")

    gameIn()
    check(waitFor(lambda: get(minFreq) != "600000", 20), "tweaks applied before SIGTERM test")
    d.send_signal(signal.SIGTERM)
    check(d.wait(timeout=10) == 0, "SIGTERM exits cleanly")
    check(get(minFreq) == "600000" and not os.path.exists(data + "/journal") and not os.path.exists(data + "/jxd.sock"), "SIGTERM restores and cleans up")

    gameOut()
    d = start()
    check(waitFor(sockUp, 10), "daemon up for permission test")
    os.chmod(data, 0o755)
    os.chmod(data + "/jxd.sock", 0o666)
    pid = os.fork()
    if pid == 0:
        os.setgid(10123)
        os.setuid(10123)
        c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        c.settimeout(3)
        try:
            c.connect(data + "/jxd.sock")
            c.sendall(b"stop\n")
            reply = c.recv(100)
            os._exit(0 if reply == b"" else 1)
        except (ConnectionResetError, BrokenPipeError):
            os._exit(0)
        except Exception:
            os._exit(2)
    _, st = os.waitpid(pid, 0)
    check(os.WEXITSTATUS(st) == 0, "non-root peer gets no reply even when the socket is world writable")
    time.sleep(0.5)
    check(run("ctl", "ping").stdout.strip() == "pong", "daemon still serving after rejected peer")
    check("IPC rejected" in logText(), "rejected peer logged")
    os.chmod(data + "/jxd.sock", 0o600)
    os.chmod(data, 0o700)
    pid = os.fork()
    if pid == 0:
        os.setgid(10123)
        os.setuid(10123)
        c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            c.connect(data + "/jxd.sock")
            os._exit(1)
        except PermissionError:
            os._exit(0)
        except Exception:
            os._exit(2)
    _, st = os.waitpid(pid, 0)
    check(os.WEXITSTATUS(st) == 0, "filesystem permissions block non-root connect")
    check(run("ctl", "stop").stdout.strip() == "ok" and d.wait(timeout=10) == 0, "ctl stop shuts down cleanly")
    check("daemon stopped cleanly" in logText(), "clean shutdown logged")
    lines = [l for l in logText().splitlines() if l]
    check(all(l.split("\t")[1] in ("S", "E") for l in lines), "log only has Success and Error entries")
    check(not subprocess.run([binary, "ctl", "--data", tmp + "/none", "ping"], capture_output=True, text=True).stdout.strip() == "pong", "ctl reports offline daemon")
    off = subprocess.run([binary, "--data", tmp + "/none", "ctl", "status"], capture_output=True, text=True)
    check(json.loads(off.stdout) == {"running": False} and off.returncode == 1, "status when daemon is offline")
finally:
    for proc in subprocess.run(["pgrep", "-f", "jxe2e"], capture_output=True, text=True).stdout.split():
        try:
            os.kill(int(proc), signal.SIGKILL)
        except OSError:
            pass
    shutil.rmtree(tmp, ignore_errors=True)

print("%d checks, %d failures" % (checks, fails))
sys.exit(1 if fails else 0)
