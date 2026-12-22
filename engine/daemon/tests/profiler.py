# profiler.py
#
# By Jv3xz0
#
# 03-19-2000

import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile

import fixture as fx

binary = os.path.abspath(sys.argv[1])
here = os.path.dirname(os.path.abspath(__file__))
engine = os.path.abspath(os.path.join(here, "..", ".."))
script = engine + "/jxprofiler/jxprofiler.sh"
tmp = tempfile.mkdtemp(prefix="jxprof.")
fails = 0
checks = 0


def check(cond, msg):
    global fails, checks
    checks += 1
    if not cond:
        fails += 1
        print("FAIL: " + msg)


def generate(kind, shell="sh", eng=engine, daemon=binary):
    root = tmp + "/root-" + kind
    data = tmp + "/data-" + kind
    shutil.rmtree(root, ignore_errors=True)
    shutil.rmtree(data, ignore_errors=True)
    fx.init(root, data)
    fx.build(kind)
    env = dict(os.environ, JX_ROOT=root, JX_DATA=data, JX_DAEMON=daemon, JX_ENGINE=eng)
    r = subprocess.run([shell, script, "generate"], env=env, capture_output=True, text=True, timeout=60)
    return r, data


def effective(path):
    out = {}
    for line in open(path).read().splitlines():
        if "=" in line and not line.startswith("#"):
            k, v = line.split("=", 1)
            out[k] = v
    return out


def logOf(data):
    try:
        return open(data + "/jx.log").read()
    except OSError:
        return ""


try:
    for shell in ("sh", "bash"):
        r, data = generate("qualcomm", shell)
        check(r.returncode == 0, "generate succeeds under " + shell + ": " + r.stderr)
        eff = effective(data + "/active.conf")
        check(eff.get("family") == "qualcomm" and eff.get("generatedBy") == "jxprofiler", "family and generator recorded")
        check(eff.get("tweak.cpuFloor") == "1" and eff.get("tweak.gpuFloor") == "1" and eff.get("tweak.topUclamp") == "1", "supported groups enabled")
        check(eff.get("limit.batteryC") == "44" and eff.get("profile.balanced.ioSched") == "mq-deadline", "common values merged")
        mode = stat.S_IMODE(os.stat(data + "/active.conf").st_mode)
        check(mode == 0o600 and stat.S_IMODE(os.stat(data).st_mode) == 0o700, "private permissions")
        check("\tS\tJXProfiler: profile generated for qualcomm" in logOf(data), "success logged")

    r, data = generate("mediatek")
    eff = effective(data + "/active.conf")
    check(r.returncode == 0 and eff.get("family") == "mediatek", "mediatek family")
    check(eff.get("tweak.gpuFloor") == "0" and eff.get("tweak.cpuRate") == "0" and eff.get("tweak.topUclamp") == "0", "unsupported groups forced off")
    check(eff.get("tweak.cpuFloor") == "1" and eff.get("tweak.memSwap") == "1", "supported groups stay on")
    check(eff.get("timing.maxTrials") == "3" and eff.get("profile.balanced.cpuFloorPct") == "60" and eff.get("profile.performance.cpuCapPct") == "100", "vendor overrides win, both profiles kept")

    r, data = generate("unisoc")
    eff = effective(data + "/active.conf")
    check(eff.get("family") == "unisoc" and eff.get("limit.cpuC") == "85" and eff.get("limit.batteryC") == "43", "unisoc limits tighter")
    check(eff.get("tweak.gpuFloor") == "1" and eff.get("tweak.topUclamp") == "0", "unisoc gpu supported, uclamp not")

    r, data = generate("unknown")
    eff = effective(data + "/active.conf")
    check(r.returncode == 0 and eff.get("family") == "unknown" and eff.get("limit.cpuC") == "90", "unknown soc uses common profile")

    bad = tmp + "/engine-bad"
    shutil.copytree(engine + "/profiles", bad + "/profiles")
    with open(bad + "/profiles/common.conf", "a") as f:
        f.write("limit.cpuC=120\nbad key!=1\nprofile.balanced.cpuCapPct=abc\nprofile.performance.ioSched=$(touch " + tmp + "/pwned)\nprofile.balanced.uclampPct=99\n")
    r, data = generate("qualcomm", eng=bad)
    eff = effective(data + "/active.conf")
    text = open(data + "/active.conf").read()
    check(eff.get("limit.cpuC") == "95" and eff.get("profile.balanced.uclampPct") == "50", "unsafe limits clamped")
    check("bad key" not in text and "pwned" not in text and "abc" not in text, "invalid keys and values rejected")
    check(not os.path.exists(tmp + "/pwned") and "rejected" in logOf(data), "rejections logged as errors")
    check(re.search(r"\tE\tJXProfiler: rejected", logOf(data)) is not None, "rejection entries are Error level")

    r, data = generate("qualcomm", daemon=tmp + "/missing")
    check(r.returncode == 1 and "jxdaemon not found" in logOf(data) and not os.path.exists(data + "/active.conf"), "missing daemon reported, no profile written")

    stub = tmp + "/stub"
    os.makedirs(stub)
    with open(stub + "/pm", "w") as f:
        f.write("#!/bin/sh\nif [ \"$3\" = -3 ]; then echo package:com.user.app; echo package:com.game.two; else echo package:android; fi\n")
    os.chmod(stub + "/pm", 0o755)
    env = dict(os.environ, PATH=stub + ":" + os.environ["PATH"])
    r = subprocess.run(["sh", script, "apps"], env=env, capture_output=True, text=True)
    check(r.stdout.split() == ["u:com.user.app", "u:com.game.two", "s:android"], "apps lists user and system packages: " + r.stdout)
    r = subprocess.run(["sh", script, "nonsense"], capture_output=True, text=True)
    check(r.returncode == 2, "usage error")

    known = set()
    cfg = open(engine + "/daemon/src/config.rs").read()
    prof = set(re.findall(r'"(\w+)" => pr\.', cfg))
    for k in re.findall(r'"([\w.]+)" =>', cfg):
        known.add(k)
    groups = re.findall(r'"(\w+)"', open(engine + "/daemon/src/analysis.rs").read().split("groupNames: [&str; gCount] = [")[1].split("];")[0])
    for g in groups:
        known.add("tweak." + g)
    known |= {"family", "generatedBy", "adaptive", "cleanup", "timeline", "priority"}
    unknown = []
    for name in ("common", "mediatek", "unisoc"):
        for line in open(engine + "/profiles/" + name + ".conf").read().splitlines():
            if not line or line.startswith("#"):
                continue
            k = line.split("=")[0]
            m = re.match(r"profile\.(balanced|performance)\.(\w+)$", k)
            if m:
                if m.group(2) != "ioSched" and m.group(2) not in prof:
                    unknown.append(k)
            elif k not in known:
                unknown.append(k)
    check(not unknown, "every shipped profile key is consumed by the daemon: " + ",".join(unknown))
finally:
    shutil.rmtree(tmp, ignore_errors=True)

print("%d checks, %d failures" % (checks, fails))
sys.exit(1 if fails else 0)
