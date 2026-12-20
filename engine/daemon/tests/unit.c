/*
unit.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, checks;
#define check(cond, msg) do { checks++; if (!(cond)) { fails++; printf("FAIL line %d: %s (%s)\n", __LINE__, msg, #cond); } } while (0)

static char parent[200], root[260], dataDir[300], journalFile[320], gamesFile[320], stubDir[320];
static Ctx c;

static void mkdirs(char *path) {
  for (char *p = path + 1; *p; p++)
    if (*p == '/') { *p = 0; mkdir(path, 0755); *p = '/'; }
}

static void put(const char *rel, const char *content) {
  char p[700];
  FILE *f;
  snprintf(p, sizeof p, "%s%s", root, rel);
  mkdirs(p);
  f = fopen(p, "w");
  if (!f) { printf("cannot write %s\n", p); exit(2); }
  fputs(content, f);
  fclose(f);
}

static void putf(const char *rel, const char *fmt, ...) {
  char b[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  put(rel, b);
}

static void rdStr(const char *rel, char *out, size_t n) {
  char p[700];
  snprintf(p, sizeof p, "%s%s", root, rel);
  if (fsReadReal(p, out, n) < 0) out[0] = 0;
  trimEnd(out);
}

static long rdNum(const char *rel) {
  char b[64];
  rdStr(rel, b, sizeof b);
  return b[0] ? atol(b) : -1;
}

static void policy(int id, const char *cpus, const char *freqs, int cap, int tunable) {
  char d[200], f[300];
  double v[32], cv[32];
  int n = parseNums(freqs, v, 32), nc = parseNums(cpus, cv, 32);
  snprintf(d, sizeof d, "/sys/devices/system/cpu/cpufreq/policy%d", id);
  snprintf(f, sizeof f, "%s/related_cpus", d); put(f, cpus);
  snprintf(f, sizeof f, "%s/cpuinfo_min_freq", d); putf(f, "%.0f", v[0]);
  snprintf(f, sizeof f, "%s/cpuinfo_max_freq", d); putf(f, "%.0f", v[n - 1]);
  snprintf(f, sizeof f, "%s/scaling_min_freq", d); putf(f, "%.0f", v[0]);
  snprintf(f, sizeof f, "%s/scaling_max_freq", d); putf(f, "%.0f", v[n - 1]);
  snprintf(f, sizeof f, "%s/scaling_cur_freq", d); putf(f, "%.0f", v[n / 2]);
  snprintf(f, sizeof f, "%s/scaling_governor", d); put(f, tunable ? "schedutil" : "sugov_ext");
  snprintf(f, sizeof f, "%s/scaling_available_frequencies", d); put(f, freqs);
  if (tunable) {
    snprintf(f, sizeof f, "%s/schedutil/up_rate_limit_us", d); put(f, "5000");
    snprintf(f, sizeof f, "%s/schedutil/down_rate_limit_us", d); put(f, "5000");
  }
  if (cap)
    for (int i = 0; i < nc; i++) {
      snprintf(f, sizeof f, "/sys/devices/system/cpu/cpu%d/cpu_capacity", (int)cv[i]);
      putf(f, "%d", cap);
    }
}

static void common(const char *man, const char *model, const char *plat, const char *hw) {
  put("/props/sys.boot_completed", "1");
  put("/props/ro.product.brand", "Acme");
  put("/props/ro.product.model", "Phone 1");
  put("/props/ro.build.version.release", "14");
  put("/props/ro.build.version.sdk", "34");
  if (man[0]) put("/props/ro.soc.manufacturer", man);
  if (model[0]) put("/props/ro.soc.model", model);
  put("/props/ro.board.platform", plat);
  put("/props/ro.hardware", hw);
  put("/proc/sys/kernel/osrelease", "5.15.100-android13");
  put("/proc/sys/kernel/random/boot_id", "BOOT-A");
  put("/proc/sys/vm/swappiness", "100");
  put("/proc/sys/vm/watermark_scale_factor", "10");
  put("/proc/sys/vm/min_free_kbytes", "8192");
  put("/proc/meminfo", "MemTotal: 8000000 kB\nMemFree: 1000000 kB\nMemAvailable: 3000000 kB\nSwapTotal: 4000000 kB\nSwapFree: 3000000 kB\n");
  put("/sys/block/sda/queue/read_ahead_kb", "128");
  put("/sys/block/sda/queue/scheduler", "[none] mq-deadline kyber");
  put("/sys/block/sda/size", "250000000");
  put("/sys/block/sda/removable", "0");
  put("/sys/block/sda/stat", "100 0 800 50 100 0 800 90 0 120 140 0 0 0 0");
  put("/sys/block/loop0/queue/read_ahead_kb", "128");
  put("/sys/class/thermal/thermal_zone0/type", "cpu-0-0-usr");
  put("/sys/class/thermal/thermal_zone0/temp", "45000");
  put("/sys/class/thermal/thermal_zone1/type", "gpuss-0-usr");
  put("/sys/class/thermal/thermal_zone1/temp", "42000");
  put("/sys/class/power_supply/battery/temp", "330");
  put("/sys/class/power_supply/battery/capacity", "80");
  put("/sys/class/power_supply/battery/status", "Discharging");
  put("/proc/pressure/cpu", "some avg10=0.00 avg60=0.00 avg300=0.00 total=1000\n");
  put("/proc/pressure/memory", "some avg10=0.00 avg60=0.00 avg300=0.00 total=500\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=100\n");
  put("/proc/pressure/io", "some avg10=0.00 avg60=0.00 avg300=0.00 total=700\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=300\n");
  put("/proc/vmstat", "allocstall_normal 0\npgscan_direct 0\npswpin 0\npswpout 0\nworkingset_refault_file 0\npgmajfault 0\n");
  put("/proc/interrupts", "           CPU0       CPU1\n  1:        100        200   GIC  timer\n  2:         50         50   GIC  ufs\n");
}

static void fixture(int kind) {
  static int seq;
  snprintf(root, sizeof root, "%s/r%d", parent, ++seq);
  mkdir(root, 0755);
  fsSetRoot(root);
  if (kind == 0) {
    common("QTI", "SM8550", "kalama", "qcom");
    policy(0, "0 1 2 3", "400000 800000 1200000 1600000 2000000", 400, 1);
    policy(4, "4 5 6", "500000 1000000 1500000 2000000 2800000", 800, 1);
    policy(7, "7", "600000 1200000 1800000 2400000 3000000", 1024, 1);
    put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/min_freq", "285000000");
    put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/max_freq", "680000000");
    put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/cur_freq", "285000000");
    put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/available_frequencies", "285000000 400000000 500000000 600000000 680000000");
    put("/sys/class/kgsl/kgsl-3d0/devfreq/min_freq", "285000000");
    put("/sys/class/kgsl/kgsl-3d0/devfreq/max_freq", "680000000");
    put("/sys/class/kgsl/kgsl-3d0/devfreq/available_frequencies", "285000000 400000000 500000000 600000000 680000000");
    put("/sys/class/devfreq/soc:qcom,gpubw/min_freq", "0");
    put("/sys/class/devfreq/soc:qcom,gpubw/max_freq", "9000");
    put("/sys/class/devfreq/soc:qcom,gpubw/cur_freq", "0");
    put("/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage", "42 %");
    put("/sys/class/kgsl/kgsl-3d0/gpu_model", "Adreno740");
    put("/dev/cpuctl/top-app/cpu.uclamp.min", "0.00");
    put("/sys/class/kgsl/kgsl-3d0/throttling", "1");
  } else if (kind == 1) {
    common("MediaTek", "MT6893", "mt6893", "mt6893");
    policy(0, "0 1 2 3", "500000 1000000 1500000 2000000", 0, 0);
    policy(4, "4 5 6 7", "800000 1600000 2200000 2600000", 0, 0);
    put("/sys/kernel/ged/hal/gpu_utilization", "35 12 3");
  } else {
    common("", "", "ums9230", "ums9230");
    policy(0, "0 1 2 3 4 5", "614400 1000000 1500000 1800000", 0, 1);
    policy(6, "6 7", "800000 1500000 2000000 2200000", 0, 1);
    put("/sys/class/devfreq/60000000.gpu/min_freq", "256000000");
    put("/sys/class/devfreq/60000000.gpu/max_freq", "850000000");
    put("/sys/class/devfreq/60000000.gpu/cur_freq", "256000000");
    put("/sys/class/devfreq/60000000.gpu/available_frequencies", "256000000 384000000 512000000 640000000 850000000");
  }
}

static void ctxInit(Ctx *x) {
  memset(x, 0, sizeof *x);
  planDefaults(&x->plan);
  devDetect(&x->dev);
  cpuDiscover(&x->topo);
  gpuDiscover(&x->gpu);
  ioDiscover(&x->blk);
  thermDiscover(&x->therm);
}

static void testClassifyAndDevices(void) {
  check(socClassify("QTI", "kalama", "qcom", "") == socQualcomm, "qti");
  check(socClassify("MediaTek", "mt6893", "mt6893", "") == socMediatek, "mtk man");
  check(socClassify("", "mt6765", "", "") == socMediatek, "mtk plat");
  check(socClassify("", "ums9230", "", "") == socUnisoc, "unisoc ums");
  check(socClassify("", "sp9863a", "", "") == socUnisoc, "unisoc sp");
  check(socClassify("", "exynos2100", "", "") == socExynos, "exynos");
  check(socClassify("Google", "zuma", "", "") == socTensor, "tensor");
  check(socClassify("", "", "qcom", "") == socQualcomm, "qcom hw");
  check(socClassify("", "", "", "") == socUnknown, "unknown");
  fixture(0);
  ctxInit(&c);
  check(c.dev.soc == socQualcomm && !strcmp(c.dev.socName, "SM8550") && c.dev.sdk == 34, "qcom device");
  check(!strcmp(c.dev.gpuVendor, "adreno") && !strcmp(c.dev.gpuName, "Adreno740"), "adreno gpu");
  check(!strcmp(c.dev.bootId, "BOOT-A") && !strcmp(c.dev.kernel, "5.15.100-android13"), "boot id and kernel");
  check(c.topo.nPol == 3 && c.topo.nCpu == 8, "three clusters");
  check(!strcmp(cpuRoleName(c.topo.pol[0].role), "little") && !strcmp(cpuRoleName(c.topo.pol[1].role), "big") &&
            !strcmp(cpuRoleName(c.topo.pol[2].role), "prime"), "roles little/big/prime");
  check(cpuIsBig(&c.topo, 7) && cpuIsBig(&c.topo, 5) && !cpuIsBig(&c.topo, 1), "big detection");
  check(c.gpu.ok && c.gpu.nFreq == 5 && strstr(c.gpu.dir, "kgsl-3d0") && !strstr(c.gpu.dir, "gpubw"), "gpu node excludes bw");
  check(!isnan(gpuUtil(&c.gpu)) && fabs(gpuUtil(&c.gpu) - 42) < 0.01, "gpu util");
  put("/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage", "0\n");
  {
    Gpu idle = c.gpu;
    idle.live = 0;
    check(isnan(gpuUtil(&idle)), "source never above zero is unavailable");
    check(gpuUtil(&c.gpu) == 0, "zero from proven source is real");
  }
  check(c.blk.n == 1 && !strcmp(c.blk.name[0], "sda"), "block devices exclude loop");
  fixture(1);
  ctxInit(&c);
  check(c.dev.soc == socMediatek, "mtk device");
  check(c.topo.nPol == 2 && !c.gpu.ok && c.gpu.utilPath[0], "mtk no devfreq but ged util");
  check(!strcmp(cpuRoleName(c.topo.pol[0].role), "little") && !strcmp(cpuRoleName(c.topo.pol[1].role), "big"), "mtk roles by freq");
  fixture(2);
  ctxInit(&c);
  check(c.dev.soc == socUnisoc && c.gpu.ok, "unisoc device and gpu");
  {
    static Wr w[maxWrites];
    int n = socPlan(&c, 2, w, maxWrites), hit = 0;
    for (int i = 0; i < n; i++) hit += strstr(w[i].path, ".gpu/min_freq") != NULL;
    check(hit == 1, "unisoc boost floors the gpu");
  }
}

static void testProbe(void) {
  fixture(0);
  ctxInit(&c);
  twProbe(&c);
  for (int g = 0; g < gCount; g++) check(c.supported[g], groupNames[g]);
  fixture(1);
  ctxInit(&c);
  twProbe(&c);
  check(c.supported[gCpuFloor] && c.supported[gMemSwap] && c.supported[gIoSched], "mtk supported set");
  check(!c.supported[gGpuFloor] && strstr(c.why[gGpuFloor], "devfreq"), "mtk gpu unsupported with reason");
  check(!c.supported[gCpuRate] && !c.supported[gTopUclamp], "mtk rate and uclamp unsupported");
  fixture(2);
  ctxInit(&c);
  twProbe(&c);
  check(c.supported[gGpuFloor] && c.supported[gCpuRate] && !c.supported[gTopUclamp], "unisoc set");
}

static void testPlanners(void) {
  static Wr w[maxWrites];
  char why[96];
  int n;
  fixture(0);
  ctxInit(&c);
  n = twPlan(&c, gCpuFloor, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 3, "three floors");
  check(!strcmp(w[0].val, "1200000") && !strcmp(w[1].val, "2000000") && !strcmp(w[2].val, "1800000"), "floor values from freq tables");
  put("/sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq", "1200000");
  n = twPlan(&c, gCpuFloor, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 2, "raise only skips cluster already above target");
  n = twPlan(&c, gCpuFloor, &c.plan.prof[0], 1u << 2, w, maxWrites, why, sizeof why);
  check(n == 1 && strstr(w[0].path, "policy7"), "cluster mask targets one cluster");
  n = twPlan(&c, gGpuFloor, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "500000000"), "gpu floor raised to balanced target");
  n = twPlan(&c, gGpuFloor, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && strstr(w[0].path, "/min_freq") && !strcmp(w[0].val, "680000000"), "performance pins gpu min at max");
  n = twPlan(&c, gTopUclamp, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "40.00"), "uclamp");
  n = twPlan(&c, gTopUclamp, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "100.00"), "performance uclamp at max");
  n = twPlan(&c, gMemSwap, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "60"), "swappiness lowered");
  put("/proc/sys/vm/swappiness", "60");
  n = twPlan(&c, gMemSwap, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 0, "swappiness never raised");
  put("/proc/meminfo", "MemTotal: 3800000 kB\nMemFree: 300000 kB\nMemAvailable: 900000 kB\nSwapTotal: 4194300 kB\nSwapFree: 1500000 kB\n");
  put("/proc/sys/vm/swappiness", "100");
  n = twPlan(&c, gMemSwap, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "40"), "low ram caps swappiness lower");
  put("/proc/sys/vm/swappiness", "60");
  put("/proc/meminfo", "MemTotal: 8000000 kB\nMemFree: 1000000 kB\nMemAvailable: 3000000 kB\nSwapTotal: 4000000 kB\nSwapFree: 3000000 kB\n");
  n = twPlan(&c, gMemReclaim, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 2 && !strcmp(w[0].val, "40") && !strcmp(w[1].val, "32768"), "reclaim raises watermark and free-page reserve");
  n = twPlan(&c, gIoSched, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "mq-deadline"), "io scheduler from available list");
  n = twPlan(&c, gIoReadAhead, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "32"), "read ahead lowered");
  n = twPlan(&c, gCpuRate, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 3 && !strcmp(w[0].val, "500"), "rate limit lowered");
}

static void testFrames(void) {
  static FrameAcc acc;
  static char text[40000];
  int64_t ts[200];
  double period;
  FrameStats st;
  size_t n = 0;
  n += (size_t)snprintf(text + n, sizeof text - n, "16666666\n");
  for (int i = 0; i < 100; i++)
    n += (size_t)snprintf(text + n, sizeof text - n, "%lld %lld %lld\n", 1000000000LL + i * 16666667LL,
                          1000000000LL + i * 16666667LL + 2000000, 1000000000LL + i * 16666667LL + 1000000);
  n += (size_t)snprintf(text + n, sizeof text - n, "9223372036854775807 9223372036854775807 9223372036854775807\n");
  check(frameParseLatency(text, ts, 200, &period) == 100 && fabs(period - 16.666666) < 0.001, "parse skips pending frames");
  frameAccReset(&acc);
  for (int i = 0; i < 100; i++) acc.ts[acc.n++] = ts[i];
  frameStatsCompute(&acc, &st);
  check(st.ok && fabs(st.fps - 60) < 0.5 && fabs(st.p95 - 16.67) < 0.2 && st.jankPct == 0 && st.freezes == 0, "steady 60 fps stats");
  frameAccReset(&acc);
  {
    int64_t t = 0;
    for (int i = 0; i < 200; i++) {
      t += (i % 10 == 9) ? 50000000LL : 16666667LL;
      acc.ts[acc.n++] = t;
    }
  }
  frameStatsCompute(&acc, &st);
  check(st.ok && st.jankPct > 8 && st.jankPct < 12 && st.p99 > 45, "janky stats");
  frameAccReset(&acc);
  acc.ts[acc.n++] = 1;
  frameStatsCompute(&acc, &st);
  check(!st.ok, "too few frames not ok");
}

static void testClampAndRelease(void) {
  static Engine e;
  char err[256], p[700];
  Wr w = { 0 };
  Wr blind = { 0 };
  fixture(0);
  engInit(&e, journalFile, "BOOT-A");
  snprintf(w.path, sizeof w.path, "/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq");
  snprintf(w.val, sizeof w.val, "3000000");
  check(engApplyGroup(&e, gCpuFloor, &w, 1, err, sizeof err) == 1, "floor applied");
  put("/sys/devices/system/cpu/cpufreq/policy7/scaling_max_freq", "1800000");
  put(w.path, "1800000");
  check(engRevertAll(&e) == 0 && rdNum(w.path) == 600000, "clamped floor still restored");
  snprintf(p, sizeof p, "%s/proc", root);
  mkdir(p, 0755);
  snprintf(p, sizeof p, "%s/proc/force", root);
  check(symlink("/dev/full", p) == 0, "rejecting node");
  snprintf(blind.path, sizeof blind.path, "/proc/force");
  snprintf(blind.val, sizeof blind.val, "0");
  snprintf(blind.restore, sizeof blind.restore, "-1");
  check(engApplyGroup(&e, gSoc, &blind, 1, err, sizeof err) < 0 && strstr(err, "release value"), "rejected release value blocks apply");
  check(engActiveCount(&e) == 0, "nothing left behind");
}

static void testEngine(void) {
  Engine e, e2;
  Wr w[2] = { { "/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq", "1800000", "" }, { "/proc/sys/vm/swappiness", "60", "" } };
  char err[160] = "", path[400];
  int rc;
  fixture(0);
  snprintf(journalFile, sizeof journalFile, "%s/journal", root);
  engInit(&e, journalFile, "BOOT-A");
  rc = engApplyGroup(&e, gCpuFloor, w, 2, err, sizeof err);
  check(rc == 2 && rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 1800000 && rdNum("/proc/sys/vm/swappiness") == 60, "apply writes");
  check(access(journalFile, F_OK) == 0 && engActiveCount(&e) == 2 && engGroupActive(&e, gCpuFloor), "journal written");
  rc = engApplyGroup(&e, gMemSwap, &w[1], 1, err, sizeof err);
  check(rc < 0 && strstr(err, "already owned"), "ownership conflict rejected");
  put("/proc/sys/vm/swappiness", "77");
  rc = engRevertGroup(&e, gCpuFloor);
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000, "restore original");
  check(rdNum("/proc/sys/vm/swappiness") == 77 && rc == 1, "externally changed value not overwritten");
  check(engActiveCount(&e) == 0 && access(journalFile, F_OK) != 0, "journal removed when empty");
  put("/proc/sys/vm/swappiness", "100");
  snprintf(path, sizeof path, "%s/sys/ro", root);
  mkdirs(path);
  check(symlink("/sys/kernel/uevent_seqnum", path) == 0, "symlink to read-only node");
  {
    Wr bad[2] = { { "/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq", "1800000", "" }, { "/sys/ro", "99999", "" } };
    rc = engApplyGroup(&e, gCpuFloor, bad, 2, err, sizeof err);
    check(rc < 0 && strstr(err, "write"), "failed write reports error");
    check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000 && engActiveCount(&e) == 0, "group rolled back after failure");
  }
  rc = engApplyGroup(&e, gCpuFloor, w, 2, err, sizeof err);
  engInit(&e2, journalFile, "BOOT-A");
  rc = engRecover(&e2);
  check(rc == 2 && rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000 && rdNum("/proc/sys/vm/swappiness") == 100, "crash recovery restores");
  check(access(journalFile, F_OK) != 0, "journal cleared after recovery");
  engInit(&e, journalFile, "BOOT-A");
  rc = engApplyGroup(&e, gCpuFloor, w, 2, err, sizeof err);
  engInit(&e2, journalFile, "BOOT-B");
  rc = engRecover(&e2);
  check(rc == 0 && rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 1800000 && access(journalFile, F_OK) != 0, "stale journal after reboot is discarded without writing");
  put("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq", "600000");
  put("/proc/sys/vm/swappiness", "100");
  engInit(&e, journalFile, "BOOT-A");
  rc = engApplyGroup(&e, gCpuFloor, w, 2, err, sizeof err);
  engPanicRestore(&e);
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000 && rdNum("/proc/sys/vm/swappiness") == 100, "panic restore");
  put("/sys/block/sda/queue/scheduler", "[none] mq-deadline kyber");
  {
    Wr sw = { "/sys/block/sda/queue/scheduler", "mq-deadline", "" };
    char cur[64];
    engInit(&e, journalFile, "BOOT-A");
    rc = engApplyGroup(&e, gIoSched, &sw, 1, err, sizeof err);
    check(rc == 1, "scheduler applied");
    check(engReadVal("/sys/block/sda/queue/scheduler", cur, sizeof cur) == 0 && !strcmp(cur, "mq-deadline"), "scheduler read back");
    put("/sys/block/sda/queue/scheduler", "none [mq-deadline] kyber");
    engRevertGroup(&e, gIoSched);
    rdStr("/sys/block/sda/queue/scheduler", cur, sizeof cur);
    check(!strcmp(cur, "none") || !strcmp(cur, "none [mq-deadline] kyber") || !strcmp(cur, "[none] mq-deadline kyber"), "scheduler revert attempted");
  }
}

static void zenStub(void) {
  char p[400];
  static int done;
  if (done) return;
  done = 1;
  snprintf(stubDir, sizeof stubDir, "%s/stub", parent);
  mkdir(stubDir, 0755);
  snprintf(p, sizeof p, "%s/settings", stubDir);
  {
    FILE *f = fopen(p, "w");
    fputs("#!/bin/sh\ncat \"$ZENFILE\"\n", f);
    fclose(f);
    chmod(p, 0755);
  }
  snprintf(p, sizeof p, "%s/cmd", stubDir);
  {
    FILE *f = fopen(p, "w");
    fputs("#!/bin/sh\nif [ \"$3\" = priority ]; then echo 1 > \"$ZENFILE\"; else echo 0 > \"$ZENFILE\"; fi\n", f);
    fclose(f);
    chmod(p, 0755);
  }
  snprintf(p, sizeof p, "%s/zen", parent);
  setenv("ZENFILE", p, 1);
  snprintf(p, sizeof p, "%s:%s", stubDir, getenv("PATH"));
  setenv("PATH", p, 1);
}

static void setZen(int v) {
  char p[400];
  FILE *f;
  snprintf(p, sizeof p, "%s/zen", parent);
  f = fopen(p, "w");
  fprintf(f, "%d\n", v);
  fclose(f);
}

static int getZen(void) {
  char p[400], b[16] = "";
  FILE *f;
  snprintf(p, sizeof p, "%s/zen", parent);
  f = fopen(p, "r");
  if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
  return atoi(b);
}

static void testDnd(void) {
  Engine e;
  fixture(0);
  zenStub();
  snprintf(journalFile, sizeof journalFile, "%s/journal", root);
  engInit(&e, journalFile, "BOOT-A");
  setZen(0);
  check(dndApply(&e) == 1 && getZen() == 1 && e.dnd, "dnd enabled when off");
  check(dndRestore(&e) == 1 && getZen() == 0 && !e.dnd, "dnd restored");
  setZen(2);
  check(dndApply(&e) == 0 && !e.dnd && getZen() == 2, "stronger user dnd left unchanged");
  setZen(0);
  dndApply(&e);
  setZen(0);
  dndRestore(&e);
  check(getZen() == 0 && !e.dnd, "externally changed dnd not touched again");
}

static void latencyFile(const char *name, int from, int to) {
  char p[400];
  FILE *f;
  snprintf(p, sizeof p, "%s/lat/%s", parent, name);
  f = fopen(p, "w");
  fprintf(f, "16666666\n");
  for (int i = from; i < to; i++)
    fprintf(f, "%lld %lld %lld\n", 1000000000LL + i * 16666667LL, 1000000000LL + i * 16666667LL + 1000000, 1000000000LL + i * 16666667LL);
  fprintf(f, "9223372036854775807 9223372036854775807 9223372036854775807\n");
  fclose(f);
}

static void testFrameSampler(void) {
  static FrameAcc acc;
  char p[400];
  FILE *f;
  int n;
  zenStub();
  snprintf(p, sizeof p, "%s/dumpsys", stubDir);
  f = fopen(p, "w");
  fputs("#!/bin/sh\n"
        "if [ \"$2\" = --list ]; then\n"
        "printf 'com.android.systemui.ImageWallpaper#0\\ncom.example.game/com.example.game.MainActivity#0\\n"
        "Background for SurfaceView[com.example.game/com.example.game.MainActivity]#0\\n"
        "SurfaceView[com.example.game/com.example.game.MainActivity]#0(BLAST)#1\\n'\n"
        "elif [ \"$2\" = --latency ]; then\n"
        "case \"$3\" in\n"
        "SurfaceView*) cat \"$LATDIR/sv.txt\" ;;\n"
        "com.example.game*) cat \"$LATDIR/act.txt\" ;;\n"
        "esac\nfi\n", f);
  fclose(f);
  chmod(p, 0755);
  snprintf(p, sizeof p, "%s/lat", parent);
  mkdir(p, 0755);
  setenv("LATDIR", p, 1);
  latencyFile("sv.txt", 0, 20);
  latencyFile("act.txt", 0, 2);
  frameAccReset(&acc);
  n = frameSampleSf("com.example.game", &acc);
  check(n == 20 && acc.n == 20 && strstr(acc.layer, "SurfaceView") && !strstr(acc.layer, "Background"), "busiest app layer chosen over idle and background layers");
  check(fabs(acc.periodMs - 16.666666) < 0.01, "refresh period parsed");
  latencyFile("sv.txt", 10, 40);
  n = frameSampleSf("com.example.game", &acc);
  check(acc.n == 40 && n == 30, "overlapping ring buffer samples are not double counted");
  for (int i = 1; i < acc.n; i++)
    if (acc.ts[i] <= acc.ts[i - 1]) { check(0, "timestamps strictly increase"); break; }
  frameAccReset(&acc);
  acc.last = 1000000000LL + 30 * 16666667LL + 1000000;
  frameSampleSf("com.example.game", &acc);
  check(acc.n == 9 && acc.ts[0] > acc.last - 1 - 16666667LL * 9, "frames before the window start are skipped");
  frameAccReset(&acc);
  latencyFile("sv.txt", 0, 0);
  latencyFile("act.txt", 0, 0);
  check(frameSampleSf("com.example.game", &acc) < 0 && acc.n == 0, "no frames yields an empty window, not a crash");
  check(frameSampleSf("com.example.game", &acc) < 0 && acc.n == 0, "failed layer lookups back off instead of spawning every tick");
  latencyFile("sv.txt", 0, 5);
  for (int i = 0; i < 4; i++) frameSampleSf("com.example.game", &acc);
  check(acc.n == 5 && strstr(acc.layer, "SurfaceView"), "layer found again after backoff");
}

static void blank(WinStats *w) {
  memset(w, 0, sizeof *w);
  for (int i = 0; i < maxCpus; i++) w->coreUtil[i] = NAN;
  for (int i = 0; i < maxPolicies; i++) w->cluUtil[i] = w->cluMaxCore[i] = w->cluFreqPct[i] = NAN;
  w->cpuPsi = w->memPsiSome = w->memPsiFull = w->ioPsiSome = w->ioPsiFull = NAN;
  w->allocstall = w->swapPages = w->refaults = w->directScan = NAN;
  w->ioAwaitMs = w->ioUtilPct = w->ioReadShare = w->ioIops = NAN;
  w->gpuUtil = w->gpuFreqPct = w->tCpu = w->tGpu = w->tBat = w->irqPerSec = w->irqSkew = NAN;
  w->nClu = 3;
  w->nCpu = 8;
}

static void testBottlenecks(void) {
  WinStats w;
  Findings f;
  int cand[maxCand], n;
  fixture(0);
  ctxInit(&c);
  for (int g = 0; g < gCount; g++) c.plan.enabled[g] = c.supported[g] = 1;
  blank(&w);
  anaClassify(&c, &w, &f);
  check(anaCandidates(&c, &f, cand, maxCand) == 0, "no data no findings");
  w.cluMaxCore[2] = 92;
  w.cluFreqPct[2] = 35;
  w.gpuUtil = 95;
  w.gpuFreqPct = 60;
  anaClassify(&c, &w, &f);
  n = anaCandidates(&c, &f, cand, maxCand);
  check(f.on[fnDvfsLag] && (f.cluMask & 4u) && !(f.cluMask & 1u), "dvfs lag flags only the lagging cluster");
  check(f.on[fnGpuBound] && f.on[fnGpuFreqLag] && !f.on[fnGpuSaturated], "gpu bound with freq lag");
  check(n == 3 && cand[0] == gCpuFloor && cand[1] == gCpuRate && cand[2] == gGpuFloor, "candidate order");
  w.gpuFreqPct = 98;
  anaClassify(&c, &w, &f);
  check(f.on[fnGpuSaturated] && !f.on[fnGpuFreqLag], "gpu saturated at max clock gets no gpu tweak");
  blank(&w);
  w.allocstall = 80;
  w.swapPages = 5000;
  w.ioAwaitMs = 30;
  w.ioReadShare = 0.8;
  anaClassify(&c, &w, &f);
  n = anaCandidates(&c, &f, cand, maxCand);
  check(f.on[fnMemReclaim] && f.on[fnMemSwap] && f.on[fnIoLatency] && !f.on[fnIoInterference] && n == 3, "memory and storage findings");
  w.ioReadShare = 0.1;
  anaClassify(&c, &w, &f);
  check(f.on[fnIoInterference] && !f.on[fnIoLatency], "write heavy io is interference");
  blank(&w);
  w.cluMaxCore[2] = 95;
  w.cluFreqPct[2] = 30;
  w.tCpu = 88;
  anaClassify(&c, &w, &f);
  check(f.on[fnThermal] && anaCandidates(&c, &f, cand, maxCand) == 0, "thermal bound never tuned");
  blank(&w);
  w.hotN = 1;
  w.hot[0].cpuPct = 90;
  w.hot[0].bigShare = 0.1;
  w.hot[0].waitUs = 3000;
  anaClassify(&c, &w, &f);
  n = anaCandidates(&c, &f, cand, maxCand);
  check(f.on[fnPlacement] && f.on[fnSchedLatency] && n == 1 && cand[0] == gTopUclamp, "placement and latency map to uclamp");
  w.hot[0].waitUs = 70;
  w.cpuPsi = 30;
  anaClassify(&c, &w, &f);
  check(!f.on[fnSchedLatency], "background cpu pressure is not game thread latency");
  w.irqSkew = 6;
  w.irqPerSec = 9000;
  anaClassify(&c, &w, &f);
  check(f.on[fnIrq], "irq skew reported");
  c.plan.enabled[gTopUclamp] = 0;
  check(anaCandidates(&c, &f, cand, maxCand) == 0, "disabled group never a candidate");
}

static void fr(WinStats *w, double fps, double p95, double jank, int count) {
  blank(w);
  w->fr.ok = 1;
  w->fr.fps = fps;
  w->fr.p95 = p95;
  w->fr.jankPct = jank;
  w->fr.count = count;
}

static void testVerdict(void) {
  WinStats ref, aft;
  Delta d;
  fixture(0);
  ctxInit(&c);
  fr(&ref, 45, 30, 10, 300);
  fr(&aft, 58, 18, 2, 400);
  check(anaVerdict(&c, &ref, &aft, 0.02, 0.02, 1, &d) == vdImproved, "improved");
  fr(&aft, 45, 40, 10, 300);
  check(anaVerdict(&c, &ref, &aft, 0.02, 0.02, 1, &d) == vdRegressed, "regressed on p95");
  fr(&aft, 45.5, 29.5, 9.5, 300);
  check(anaVerdict(&c, &ref, &aft, 0.02, 0.02, 1, &d) == vdNeutral, "neutral inside margin");
  fr(&aft, 58, 18, 2, 20);
  check(anaVerdict(&c, &ref, &aft, 0.02, 0.02, 1, &d) == vdInconclusive, "too few frames inconclusive");
  fr(&aft, 45, 40, 10, 300);
  check(anaVerdict(&c, &ref, &aft, 0.25, 0.02, 1, &d) == vdNeutral, "noisy baseline widens margin");
  fr(&aft, 58, 18, 2, 400);
  aft.memPsiFull = 3;
  ref.memPsiFull = 0;
  check(anaVerdict(&c, &ref, &aft, 0.02, 0.02, 1, &d) == vdRegressed, "stability regression beats fps gain");
  fr(&ref, 60, 17, 0, 400);
  check(anaTargetMet(&c, &ref), "target met");
  ref.fr.jankPct = 6;
  check(!anaTargetMet(&c, &ref), "jank misses target");
}

static void testConfig(void) {
  Games g, h;
  PlanCfg p;
  fixture(0);
  snprintf(gamesFile, sizeof gamesFile, "%s/games.conf", root);
  gamesLoad(&g, gamesFile);
  check(gamesSet(&g, "com.example.game", 1, 0, "balanced", 0) == 0 && gamesSet(&g, "com.other.app", 0, 1, "performance", 0) == 0, "set games");
  check(gamesSet(&g, "bad package", 1, 0, "balanced", 0) != 0 && gamesSet(&g, "com.x.y", 1, 0, "turbo", 0) != 0, "invalid input rejected");
  gamesLoad(&h, gamesFile);
  check(h.n == 2 && gamesFind(&h, "com.other.app")->dnd == 1 && !strcmp(gamesFind(&h, "com.other.app")->profile, "performance"), "games round trip");
  gamesSet(&h, "com.other.app", 0, 0, "balanced", 0);
  gamesLoad(&g, gamesFile);
  check(g.n == 1 && !gamesFind(&g, "com.other.app"), "entry removed when both toggles off");
  put("/plan.conf", "# header\nfamily=qualcomm\ntweak.cpuFloor=1\ntweak.gpuFloor=0\nlimit.batteryC=41\ntiming.windowSec=10\nprofile.performance.cpuFloorPct=61\nprofile.balanced.ioSched=kyber\nunknown.key=5\n");
  snprintf(gamesFile, sizeof gamesFile, "%s/plan.conf", root);
  check(planLoad(&p, gamesFile) == 0 && p.loaded && p.enabled[gCpuFloor] && !p.enabled[gGpuFloor], "plan enables");
  check(p.limBatC == 41 && p.windowSec == 10 && p.prof[1].cpuFloorPct == 61 && !strcmp(p.prof[0].ioSched, "kyber") && !strcmp(p.family, "qualcomm"), "plan values");
  check(planLoad(&p, "/nonexistent/plan") != 0 && !p.loaded, "missing plan not loaded");
}

static void testForeground(void) {
  Fg f;
  Games g;
  char p[300];
  fixture(0);
  put("/dev/cpuset/top-app/cgroup.procs", "4242\n4300\n99\n4400\n");
  put("/proc/4242/cmdline", "com.example.game");
  put("/proc/4242/oom_score_adj", "0");
  put("/proc/4300/cmdline", "com.android.launcher3");
  put("/proc/4300/oom_score_adj", "0");
  put("/proc/99/cmdline", "system_server");
  put("/proc/4400/cmdline", "com.example.game:remote");
  put("/proc/4400/oom_score_adj", "0");
  for (int pid = 4242; pid <= 4400; pid += 158) {
    snprintf(p, sizeof p, "%s/proc/%d", root, pid);
    if (chown(p, 10123, 10123)) printf("chown skipped\n");
  }
  snprintf(p, sizeof p, "%s/proc/4300", root);
  if (chown(p, 10124, 10124)) printf("chown skipped\n");
  fgDetect(&f);
  check(f.n == 2 && !strcmp(f.source, "/dev/cpuset/top-app/cgroup.procs"), "two foreground apps, system and service processes skipped");
  memset(&g, 0, sizeof g);
  snprintf(g.file, sizeof g.file, "%s/g.conf", root);
  check(fgPickGame(&f, &g) < 0, "unconfigured foreground app is not a game");
  gamesSet(&g, "com.example.game", 1, 0, "balanced", 0);
  check(fgPickGame(&f, &g) >= 0 && !strcmp(f.app[fgPickGame(&f, &g)].pkg, "com.example.game"), "configured game picked");
  put("/proc/4242/oom_score_adj", "200");
  fgDetect(&f);
  check(fgPickGame(&f, &g) < 0, "background adj is not foreground");
}

static void testJson(void) {
  Json j;
  jInit(&j);
  jOpenObj(&j, NULL);
  jInt(&j, "a", 1);
  jOpenArr(&j, "b");
  jNum(&j, NULL, 1.5, 1);
  jNum(&j, NULL, NAN, 1);
  jCloseArr(&j);
  jOpenObj(&j, "c");
  jStr(&j, "d", "x\"y");
  jBool(&j, "e", 1);
  jCloseObj(&j);
  jCloseObj(&j);
  check(!j.err && !strcmp(j.b, "{\"a\":1,\"b\":[1.5,null],\"c\":{\"d\":\"x\\\"y\",\"e\":true}}"), j.b);
  jFree(&j);
}

static int simMode, frameCounter;
static int64_t simT, genNs;
static int loadBig = 92, curPctBig = 30;
static unsigned long long busyJ[8], idleJ[8];

static int quality(void) {
  long minf = rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq");
  if (simMode == 3) return 1;
  if (simMode == 0) return minf >= 1000000 ? 1 : 0;
  if (simMode == 1) return minf >= 1000000 ? 2 : 0;
  return 0;
}

static int stubFrames(const char *pkg, FrameAcc *acc) {
  int q;
  int64_t nowNs = nowMs() * 1000000LL;
  (void)pkg;
  if (simMode == 4) return -1;
  if (!genNs) genNs = nowNs - 500000000LL;
  q = quality();
  while (genNs + 20000000LL < nowNs && acc->n < maxFrames) {
    int64_t step = 16666667LL;
    frameCounter++;
    if (q == 0 && frameCounter % 5 == 0) step = 50000000LL;
    if (q == 2 && frameCounter % 3 == 0) step = 66000000LL;
    genNs += step;
    acc->ts[acc->n++] = genNs;
    acc->last = genNs;
  }
  acc->periodMs = 16.67;
  return 1;
}

static void writeStat(int ms) {
  char b[2048];
  size_t n = 0;
  for (int i = 0; i < 8; i++) {
    unsigned long long jf = (unsigned long long)ms / 10;
    unsigned long long busy = jf * (unsigned long long)(i == 7 ? loadBig : 20) / 100;
    busyJ[i] += busy;
    idleJ[i] += jf - busy;
  }
  n += (size_t)snprintf(b + n, sizeof b - n, "cpu  0 0 0 0 0 0 0 0 0 0\n");
  for (int i = 0; i < 8; i++)
    n += (size_t)snprintf(b + n, sizeof b - n, "cpu%d %llu 0 0 %llu 0 0 0 0 0 0\n", i, busyJ[i], idleJ[i]);
  n += (size_t)snprintf(b + n, sizeof b - n, "intr 0\n");
  put("/proc/stat", b);
  putf("/sys/devices/system/cpu/cpufreq/policy7/scaling_cur_freq", "%d", curPctBig * 30000);
}

static void simStep(void) {
  int d = sesTick(&c, simT);
  writeStat(d);
  simT += d;
  clockSet(simT);
}

static void simSetup(int mode, int unverified, int dnd) {
  char p[400];
  Game *g;
  fixture(0);
  simMode = mode;
  frameCounter = 0;
  genNs = 0;
  loadBig = 92;
  curPctBig = 30;
  memset(busyJ, 0, sizeof busyJ);
  memset(idleJ, 0, sizeof idleJ);
  snprintf(dataDir, sizeof dataDir, "%s/data", root);
  mkdir(dataDir, 0700);
  snprintf(journalFile, sizeof journalFile, "%s/journal", dataDir);
  snprintf(gamesFile, sizeof gamesFile, "%s/games.conf", dataDir);
  snprintf(p, sizeof p, "%s/jx.log", dataDir);
  unlink(p);
  logOpen(p, 131072);
  ctxInit(&c);
  c.plan.loaded = 1;
  c.plan.adaptive = 1;
  c.plan.unverified = unverified;
  for (int g2 = 0; g2 < gCount; g2++) c.plan.enabled[g2] = 1;
  c.plan.warmupSec = 1;
  c.plan.windowSec = 3;
  c.plan.settleSec = 1;
  c.plan.sampleMs = 500;
  c.plan.idleMs = 1000;
  c.plan.minFrames = 50;
  c.plan.maxBaselineSec = 10;
  twProbe(&c);
  engInit(&c.eng, journalFile, c.dev.bootId);
  sesInit(&c);
  gamesLoad(&c.games, gamesFile);
  gamesSet(&c.games, "com.example.game", 1, dnd, "balanced", 0);
  g = gamesFind(&c.games, "com.example.game");
  check(g != NULL, "game configured");
  frameSource = stubFrames;
  put("/dev/cpuset/top-app/cgroup.procs", "4242\n");
  put("/proc/4242/cmdline", "com.example.game");
  put("/proc/4242/oom_score_adj", "0");
  snprintf(p, sizeof p, "%s/proc/4242", root);
  if (chown(p, 10123, 10123)) printf("chown skipped\n");
  simT = 1000;
  clockSet(simT);
  writeStat(100);
}

static int runUntil(Phase ph, int maxSteps) {
  for (int i = 0; i < maxSteps; i++) {
    simStep();
    if (c.ses.active && c.ses.ph == ph) return 1;
  }
  return 0;
}

static void leaveGame(void) {
  put("/dev/cpuset/top-app/cgroup.procs", "");
  for (int i = 0; i < 16 && c.ses.active; i++) simStep();
}

static void testLogHas(const char *needle) {
  char out[65536], p[400];
  snprintf(p, sizeof p, "%s/jx.log", dataDir);
  logTail(p, 200, out, sizeof out);
  check(strstr(out, needle) != NULL, needle);
}

static int testLogCount(const char *needle) {
  char out[65536], p[400];
  int n = 0;
  snprintf(p, sizeof p, "%s/jx.log", dataDir);
  logTail(p, 200, out, sizeof out);
  for (const char *q = out; (q = strstr(q, needle)); q++) n++;
  return n;
}

static void testSessionImprove(void) {
  simSetup(0, 0, 0);
  check(runUntil(phSteady, 200), "reaches steady");
  check(c.ses.ver == vsVerified && c.ses.nKept == 1, "verified with one kept group");
  check(c.ses.res[0].group == gCpuFloor && c.ses.res[0].v == vdImproved, "cpuFloor measured improved");
  check(c.ses.nRes >= 2 && c.ses.res[1].group == gCpuRate && c.ses.res[1].v == vdNeutral, "cpuRate measured neutral and reverted");
  check(c.ses.fnd.on[fnDvfsLag] && (c.ses.fnd.cluMask & 4u), "dvfs lag detected before tweaking");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 1800000, "kept floor stays applied");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq") == 400000, "unflagged cluster untouched");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/schedutil/up_rate_limit_us") == 5000, "neutral change reverted");
  check(engGroupActive(&c.eng, gCpuFloor) && !engGroupActive(&c.eng, gCpuRate) && access(journalFile, F_OK) == 0, "journal holds only kept group");
  testLogHas("kept cpuFloor");
  testLogHas("reverted cpuRate");
  put("/dev/cpuset/top-app/cgroup.procs", "");
  for (int i = 0; i < 4; i++) simStep();
  check(c.ses.active && engGroupActive(&c.eng, gCpuFloor), "short app switch keeps tweaks applied");
  put("/dev/cpuset/top-app/cgroup.procs", "4242\n");
  simStep();
  check(c.ses.miss == 0, "return to game clears the exit count");
  leaveGame();
  check(!c.ses.active, "session ends after game leaves");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000 && access(journalFile, F_OK) != 0, "everything restored on exit");
  testLogHas("all changes restored");
}

static void testSessionRegress(void) {
  simSetup(1, 0, 0);
  check(runUntil(phSteady, 200), "reaches steady");
  check(c.ses.ver == vsNoGain && c.ses.nKept == 0, "nothing kept");
  check(c.ses.res[0].group == gCpuFloor && c.ses.res[0].v == vdRegressed, "regression detected");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000 && engActiveCount(&c.eng) == 0, "regressed change reverted automatically");
  testLogHas("reverted cpuFloor (regressed)");
  leaveGame();
}

static void testSessionNoFrames(void) {
  simSetup(4, 0, 0);
  check(runUntil(phSteady, 200), "reaches steady");
  check(c.ses.ver == vsUnavailable && engActiveCount(&c.eng) == 0, "unverifiable: nothing applied");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000, "no writes without frame data");
  testLogHas("tweaks not applied");
  leaveGame();
  simSetup(4, 1, 0);
  check(runUntil(phSteady, 200), "unverified mode reaches steady");
  check(c.ses.ver == vsUnverified && engGroupActive(&c.eng, gCpuFloor), "opt-in unverified mode applies defaults");
  leaveGame();
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000, "unverified changes restored");
}

static void testSessionTargetMet(void) {
  simSetup(3, 0, 0);
  check(runUntil(phSteady, 200), "reaches steady");
  check(c.ses.ver == vsNotNeeded && engActiveCount(&c.eng) == 0, "target already met: no tweaks");
  leaveGame();
}

static void testSessionMax(void) {
  simSetup(4, 0, 0);
  gamesSet(&c.games, "com.example.game", 1, 0, "performance", 0);
  check(runUntil(phSteady, 200), "max profile reaches steady without frame data");
  check(c.ses.ver == vsMax && engGroupActive(&c.eng, gCpuFloor) && engGroupActive(&c.eng, gGpuFloor), "max profile locks cpu and gpu");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 3000000 && rdNum("/sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq") == 2000000, "cpu floor at the top frequency");
  put("/sys/class/power_supply/battery/temp", "460");
  simStep();
  check(engActiveCount(&c.eng) == 0 && c.ses.ver == vsLocked, "max profile still obeys the thermal limit");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000, "max lock restored on thermal limit");
  leaveGame();
}

static void testSessionIdleSample(void) {
  char stat[256] = "4243 (UnityMain) S";
  for (int i = 0; i < 40; i++) strcat(stat, " 0");
  simSetup(0, 0, 0);
  put("/proc/4242/task/4243/stat", stat);
  c.plan.firstSampleSec = 2;
  gamesSet(&c.games, "com.example.game", 1, 0, "performance", 0);
  check(runUntil(phMeasure, 100) && runUntil(phSteady, 100), "light load window measured");
  check(!c.ses.sampled && !c.ses.ref.fr.ok, "light load sample is not the baseline");
  check(runUntil(phMeasure, 100), "light load sample is retried");
  leaveGame();
}

static void testSessionThermal(void) {
  simSetup(0, 0, 0);
  check(runUntil(phSteady, 200) && engGroupActive(&c.eng, gCpuFloor), "tuned");
  put("/sys/class/power_supply/battery/temp", "460");
  simStep();
  check(engActiveCount(&c.eng) == 0 && c.ses.lockout && c.ses.ver == vsLocked, "hard thermal limit restores everything and locks");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000, "floor restored on thermal limit");
  leaveGame();
}

static void testSessionThermalSoft(void) {
  simSetup(0, 0, 0);
  check(runUntil(phSteady, 200) && engGroupActive(&c.eng, gCpuFloor), "tuned");
  put("/sys/class/power_supply/battery/temp", "410");
  simStep();
  check(!engGroupActive(&c.eng, gCpuFloor) && c.ses.lockout, "soft thermal limit backs off group");
  leaveGame();
  simSetup(4, 0, 0);
  gamesSet(&c.games, "com.example.game", 1, 0, "performance", 0);
  check(runUntil(phSteady, 200) && engGroupActive(&c.eng, gGpuFloor), "max pinned");
  put("/sys/class/power_supply/battery/temp", "410");
  simStep();
  check(!engGroupActive(&c.eng, gCpuFloor) && !engGroupActive(&c.eng, gGpuFloor) && !engGroupActive(&c.eng, gSoc), "soft limit releases every pin");
  for (int i = 0; i < 80; i++) simStep();
  check(c.ses.lockout && c.ses.ver == vsLocked && !engGroupActive(&c.eng, gCpuFloor), "lock survives re-measure");
  leaveGame();
}

static void testSessionDnd(void) {
  zenStub();
  setZen(0);
  simSetup(3, 0, 1);
  check(runUntil(phSteady, 200), "reaches steady");
  check(getZen() == 1 && c.eng.dnd, "dnd on while game runs");
  leaveGame();
  check(getZen() == 0 && !c.eng.dnd, "dnd restored after game");
}

static void testSessionConfigChange(void) {
  simSetup(0, 0, 0);
  check(runUntil(phSteady, 200) && engGroupActive(&c.eng, gCpuFloor), "tuned");
  gamesSet(&c.games, "com.example.game", 0, 0, "balanced", 0);
  simStep();
  check(!c.ses.active && engActiveCount(&c.eng) == 0, "removing game restores immediately");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq") == 600000, "restored after removal");
}

static void testSessionNoPlan(void) {
  simSetup(0, 0, 0);
  c.plan.loaded = 0;
  for (int i = 0; i < 12; i++) simStep();
  check(c.ses.active && c.ses.ver == vsUnavailable && engActiveCount(&c.eng) == 0, "no active profile: tweaks disabled");
  leaveGame();
}

static void textIs(const char *rel, const char *want) {
  char b[128];
  rdStr(rel, b, sizeof b);
  check(!strcmp(b, want), rel);
}

static void testWrappedLayers(void) {
  static FrameAcc acc;
  char p[400];
  FILE *f;
  zenStub();
  snprintf(p, sizeof p, "%s/dumpsys", stubDir);
  f = fopen(p, "w");
  fputs("#!/bin/sh\n"
        "if [ \"$2\" = --list ]; then\n"
        "echo 'RequestedLayerState{ActivityRecordInputSink com.example.game/.Main#3 parentId=2 z=-1}'\n"
        "echo 'RequestedLayerState{SurfaceView[com.example.game/com.example.game.Main](BLAST)#169 parentId=168 z=0}'\n"
        "elif [ \"$2\" = --latency ]; then\n"
        "[ \"$3\" = 'SurfaceView[com.example.game/com.example.game.Main](BLAST)#169' ] && cat \"$LATDIR/sv.txt\"\n"
        "fi\n", f);
  fclose(f);
  chmod(p, 0755);
  snprintf(p, sizeof p, "%s/lat", parent);
  mkdir(p, 0755);
  setenv("LATDIR", p, 1);
  latencyFile("sv.txt", 0, 20);
  frameAccReset(&acc);
  check(frameSampleSf("com.example.game", &acc) == 20 && acc.n == 20, "Android 15 wrapped layer name is unwrapped");
}

static void serviceStub(const char *name, const char *body) {
  char p[400];
  FILE *f;
  snprintf(p, sizeof p, "%s/%s", stubDir, name);
  f = fopen(p, "w");
  fprintf(f, "#!/bin/sh\n%s\n", body);
  fclose(f);
  chmod(p, 0755);
}

#define gov7 "/sys/devices/system/cpu/cpufreq/policy7/scaling_governor"
#define mali "/sys/devices/platform/13040000.mali/power_policy"
#define opp "/proc/gpufreq/gpufreq_opp_freq"
#define dvfs "/sys/class/devfreq/mtk-dvfsrc-devfreq/governor"
#define eara "/sys/kernel/eara_thermal/enable"
#define svcProp "/props/init.svc.thermald"

static void socNodes(void) {
  c.dev.soc = socMediatek;
  put(mali, "coarse_demand");
  put(opp, "fixed frequency off");
  put("/proc/gpufreq/gpufreq_opp_dump", "[0] freq = 950000, volt = 1\n[1] freq = 900000, volt = 1\n");
  put(dvfs, "userspace");
  put("/sys/class/devfreq/mtk-dvfsrc-devfreq/available_frequencies", "800000000 1600000000 3200000000");
  put("/sys/class/devfreq/mtk-dvfsrc-devfreq/min_freq", "800000000");
  put("/sys/class/devfreq/mtk-dvfsrc-devfreq/max_freq", "3200000000");
  put("/sys/kernel/fpsgo/common/fpsgo_enable", "1");
  put(eara, "1");
  put(svcProp, "running");
  setenv("JXROOT", root, 1);
  zenStub();
  serviceStub("stop", "printf stopped > \"$JXROOT/props/init.svc.$1\"");
  serviceStub("start", "printf running > \"$JXROOT/props/init.svc.$1\"");
  twProbe(&c);
}

static void testSessionSoc(void) {
  simSetup(4, 0, 0);
  socNodes();
  gamesSet(&c.games, "com.example.game", 1, 0, "performance", 0);
  check(runUntil(phSteady, 200) && c.ses.ver == vsMax, "max applies without frame data");
  textIs(gov7, "performance");
  textIs(mali, "coarse_demand");
  textIs(opp, "fixed frequency off");
  textIs(dvfs, "performance");
  textIs("/sys/kernel/fpsgo/common/fpsgo_enable", "1");
  textIs(eara, "1");
  textIs(svcProp, "running");
  put(gov7, "schedutil");
  for (int i = 0; i < 12; i++) simStep();
  textIs(gov7, "performance");
  leaveGame();
  textIs(gov7, "schedutil");
  textIs(mali, "coarse_demand");
  textIs(opp, "fixed frequency off");
  textIs(dvfs, "userspace");
  textIs("/sys/kernel/fpsgo/common/fpsgo_enable", "1");
  check(access(journalFile, F_OK) != 0, "soc journal cleared");
}

static void testSessionBalancedDirect(void) {
  simSetup(4, 0, 0);
  socNodes();
  c.plan.adaptive = 0;
  c.plan.prof[0].cpuFloorPct = 60;
  c.plan.prof[0].cpuCapPct = 80;
  gamesSet(&c.games, "com.example.game", 1, 0, "balanced", 0);
  check(runUntil(phSteady, 200) && c.ses.ver == vsApplied, "balanced applies at game start");
  double low = rdNum("/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq");
  check(low >= 1800000 && low < 3000000, "balanced floors the cpu near 60 percent, not at the top");
  textIs("/sys/devices/system/cpu/cpufreq/policy7/scaling_governor", "schedutil");
  check(rdNum("/sys/devices/system/cpu/cpufreq/policy7/schedutil/up_rate_limit_us") == 500,
        "balanced applies schedutil ramp limit without trials");
  textIs("/sys/block/sda/queue/scheduler", "mq-deadline");
  check(rdNum("/proc/sys/vm/min_free_kbytes") == 32768, "balanced keeps a free-page reserve");
  check(rdNum("/proc/sys/vm/swappiness") == 100, "direct mode leaves swappiness at the vendor value");
  leaveGame();
  check(rdNum("/proc/sys/vm/swappiness") == 100, "swappiness restored on exit");
  check(rdNum("/proc/sys/vm/min_free_kbytes") == 8192, "free-page reserve restored on exit");
  check(!gamesSet(&c.games, "com.example.old", 1, 0, "max", 0), "old max profile is accepted");
  check(!strcmp(gamesFind(&c.games, "com.example.old")->profile, "performance"), "old max profile loads as performance");
}

static void testSchedulerScenarios(void) {
  static Wr w[maxWrites];
  char why[96];
  int n, bad = 0, gov = 0, lim = 0;
  fixture(0);
  ctxInit(&c);
  put("/proc/meminfo", "MemTotal: 3800000 kB\nMemFree: 300000 kB\nMemAvailable: 700000 kB\nSwapTotal: 4194300 kB\nSwapFree: 1200000 kB\n");
  put("/proc/sys/vm/swappiness", "100");
  put("/proc/sys/vm/watermark_scale_factor", "10");
  put("/proc/sys/vm/min_free_kbytes", "8192");
  put("/dev/cpuctl/top-app/cpu.uclamp.min", "0.00");
  for (int k = 0; k < c.topo.nPol; k++) {
    char p[pathLen + 32];
    snprintf(p, sizeof p, "%s/scaling_max_freq", c.topo.pol[k].dir);
    putf(p, "%lld", c.topo.pol[k].freqs[0]);
  }
  put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/max_freq", "400000000");
  put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/min_freq", "285000000");
  n = twPlan(&c, gSoc, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  for (int i = 0; i < n; i++) {
    const Policy *p = NULL;
    for (int k = 0; k < c.topo.nPol; k++)
      if (!strncmp(w[i].path, c.topo.pol[k].dir, strlen(c.topo.pol[k].dir))) p = &c.topo.pol[k];
    if (!p) continue;
    if (strstr(w[i].path, "scaling_governor")) {
      gov++;
      if (strcmp(w[i].val, "performance")) bad = 1;
    }
    if (strstr(w[i].path, "scaling_max_freq")) {
      lim++;
      if (atof(w[i].val) != (double)p->maxKhz) bad = 1;
    }
  }
  check(gov == c.topo.nPol && lim == c.topo.nPol && !bad, "performance pins governor and max on every policy");
  n = twPlan(&c, gCpuFloor, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  check(n == c.topo.nPol * 2, "performance floor plan pins every policy");
  n = twPlan(&c, gGpuFloor, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  check(n == 2 && !strcmp(w[0].val, "680000000") && !strcmp(w[1].val, "680000000"), "performance raises clamped gpu max and min");
  n = twPlan(&c, gTopUclamp, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "100.00"), "performance uclamp at max");
  n = twPlan(&c, gMemReclaim, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  check(n == 2 && !strcmp(w[0].val, "40") && !strcmp(w[1].val, "29687"), "low ram raises watermark and free-page reserve");
  n = twPlan(&c, gMemSwap, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "40"), "low ram caps swappiness");
  n = twPlan(&c, gCpuRate, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == c.topo.nPol && !strcmp(w[0].val, "500"), "schedutil ramp limit planned on every tunable policy");
  n = twPlan(&c, gIoReadAhead, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "32"), "low read-ahead planned");
  n = twPlan(&c, gIoSched, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "mq-deadline"), "io scheduler planned");
  for (int k = 0; k < c.topo.nPol; k++) {
    char p[pathLen + 32];
    snprintf(p, sizeof p, "%s/scaling_max_freq", c.topo.pol[k].dir);
    putf(p, "%lld", c.topo.pol[k].maxKhz);
  }
  n = twPlan(&c, gCpuFloor, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == c.topo.nPol, "balanced floors every policy");
  bad = 0;
  for (int i = 0; i < n; i++) {
    const Policy *p = NULL;
    for (int k = 0; k < c.topo.nPol; k++)
      if (!strncmp(w[i].path, c.topo.pol[k].dir, strlen(c.topo.pol[k].dir))) p = &c.topo.pol[k];
    if (!p) continue;
    double v = atof(w[i].val);
    if (v < p->maxKhz * 0.6 || v > p->maxKhz * 0.8) bad = 1;
  }
  check(!bad, "balanced floors stay inside 60-80 percent");
  for (int k = 0; k < c.topo.nPol; k++) {
    char p[pathLen + 64], v[valLen];
    snprintf(p, sizeof p, "%s/scaling_max_freq", c.topo.pol[k].dir);
    snprintf(v, sizeof v, "%lld", c.topo.pol[k].maxKhz);
    put(p, v);
    snprintf(p, sizeof p, "%s/scaling_min_freq", c.topo.pol[k].dir);
    put(p, v);
    snprintf(p, sizeof p, "%s/scaling_governor", c.topo.pol[k].dir);
    put(p, "performance");
    snprintf(p, sizeof p, "%s/schedutil/up_rate_limit_us", c.topo.pol[k].dir);
    put(p, "500");
  }
  put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/max_freq", "680000000");
  put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/min_freq", "680000000");
  put("/dev/cpuctl/top-app/cpu.uclamp.min", "100.00");
  put("/proc/sys/vm/watermark_scale_factor", "40");
  put("/proc/sys/vm/min_free_kbytes", "29687");
  put("/proc/sys/vm/swappiness", "40");
  put("/sys/block/sda/queue/read_ahead_kb", "32");
  put("/sys/block/sda/queue/scheduler", "mq-deadline");
  n = 0;
  n += twPlan(&c, gCpuFloor, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  n += twPlan(&c, gGpuFloor, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  n += twPlan(&c, gTopUclamp, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  n += twPlan(&c, gMemReclaim, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  n += twPlan(&c, gMemSwap, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  n += twPlan(&c, gCpuRate, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  n += twPlan(&c, gIoReadAhead, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  n += twPlan(&c, gIoSched, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 0, "applied profile plans no repeated writes");
}

static void testBatteryProtectRestore(void) {
  static const char *node = "/proc/mtk_batoc_throttling/battery_oc_protect_stop";
  Wr w = { "/proc/mtk_batoc_throttling/battery_oc_protect_stop", "stop 1", "stop 0" };
  char err[128];
  simSetup(4, 0, 0);
  put(node, "0\n");
  check(engApplyGroup(&c.eng, gThermal, &w, 1, err, sizeof err) == 1 && engBlindCount(&c.eng) == 1, "battery protect node is write only");
  engRevertGroup(&c.eng, gThermal);
  textIs(node, "stop 0");
}

static void testBackgroundAndTimeline(void) {
  static Wr w[maxWrites];
  int n, hit = 0, sbHit = 0, mtkHit = 0, schedHit = 0, ioHit = 0, storageHit = 0;
  int nrReqHit = 0, sameHit = 0, iostatHit = 0, randomHit = 0;
  char *text;
  SocVendor oldSoc;
  simSetup(4, 0, 0);
  oldSoc = c.dev.soc;
  c.dev.soc = socMediatek;
  put("/dev/cpuset/background/cpus", "0-3\n");
  put("/dev/cpuset/system-background/cpus", "0-3\n");
  put("/proc/cpufreq/cpufreq_power_mode", "0\n");
  put("/proc/cpufreq/cpufreq_cci_mode", "0\n");
  put("/sys/devices/system/cpu/eas/enable", "1\n");
  put("/proc/sys/kernel/sched_min_granularity_ns", "3000000\n");
  put("/proc/sys/kernel/sched_migration_cost_ns", "500000\n");
  put("/proc/sys/kernel/sched_autogroup_enabled", "1\n");
  put("/proc/sys/kernel/sched_child_runs_first", "0\n");
  put("/proc/sys/kernel/sched_lib_name", "none\n");
  put("/proc/sys/kernel/sched_lib_mask_force", "0\n");
  put("/sys/kernel/debug/sched_features", "NO_NEXT_BUDDY\n");
  put("/proc/oplus_scheduler/sched_assist/sched_assist_enabled", "1\n");
  put("/dev/stune/top-app/schedtune.boost", "0\n");
  put("/proc/touchpanel/game_switch_enable", "0\n");
  put("/sys/module/mmc_core/parameters/use_spi_crc", "Y\n");
  put("/sys/module/cpufreq_bouncing/parameters/enable", "1\n");
  put("/proc/sys/net/ipv4/tcp_low_latency", "0\n");
  put("/proc/sys/net/ipv4/tcp_ecn", "2\n");
  put("/proc/sys/kernel/sched_schedstats", "0\n");
  put("/sys/block/sda/queue/iostats", "1\n");
  put("/sys/block/sda/queue/add_random", "1\n");
  put("/sys/block/sda/queue/nr_requests", "128\n");
  put("/sys/class/devfreq/mmc0/governor", "simple_ondemand\n");
  put("/sys/class/devfreq/mmc0/available_frequencies", "100000000 200000000\n");
  put("/sys/kernel/fpsgo/common/fpsgo_enable", "1\n");
  n = socPlan(&c, 2, w, maxWrites);
  for (int i = 0; i < n; i++) {
    if (!strcmp(w[i].path, "/dev/cpuset/background/cpus")) hit = !strcmp(w[i].val, "0-1");
    if (!strcmp(w[i].path, "/dev/cpuset/system-background/cpus")) sbHit = 1;
    if (strstr(w[i].path, "cpufreq_power_mode") || strstr(w[i].path, "cpufreq_cci_mode") ||
        strstr(w[i].path, "eas/enable"))
      mtkHit = 1;
    if (strstr(w[i].path, "sched_min_granularity_ns") || strstr(w[i].path, "sched_migration_cost_ns") ||
        strstr(w[i].path, "sched_autogroup") || strstr(w[i].path, "sched_child_runs_first") ||
        strstr(w[i].path, "sched_lib") || strstr(w[i].path, "sched_features") ||
        strstr(w[i].path, "sched_assist") || strstr(w[i].path, "schedtune") ||
        strstr(w[i].path, "touchpanel") || strstr(w[i].path, "cpufreq_bouncing"))
      schedHit = 1;
    if (strstr(w[i].path, "tcp_") || strstr(w[i].path, "use_spi_crc") || strstr(w[i].path, "fpsgo"))
      ioHit = 1;
    if (strstr(w[i].path, "mmc0")) storageHit = 1;
    if (strstr(w[i].path, "nr_requests")) nrReqHit = 1;
    if (strstr(w[i].path, "sched_schedstats")) sameHit = 1;
    if (strstr(w[i].path, "iostats")) iostatHit = !strcmp(w[i].val, "0");
    if (strstr(w[i].path, "add_random")) randomHit = !strcmp(w[i].val, "0");
  }
  check(hit, "background apps are limited to two little cores");
  check(!sbHit, "system-background cpuset is left stock for SystemUI");
  check(!mtkHit, "mediatek vendor modes and EAS are left stock");
  check(!schedHit, "global scheduler and vendor sched knobs are left stock");
  check(!ioHit, "tcp, module flags and fpsgo are left stock");
  check(!storageHit, "storage devfreq is left stock");
  check(!nrReqHit, "block queue depth is left stock");
  check(!sameHit, "values already at target are skipped");
  check(iostatHit && randomHit, "block stats overhead is reduced");
  c.dev.soc = oldSoc;
  timelineStart("com.example.game", 1000);
  timelineTick("com.example.game", 50, 3000);
  text = timelineText();
  check(text != NULL, "timeline text is always available");
  free(text);
}

static int testLogCount(const char *needle);

static void testMemoryRelief(void) {
  simSetup(4, 0, 0);
  c.plan.cleanup = 1;
  snprintf(c.ses.pkg, sizeof c.ses.pkg, "com.example.game");
  put("/dev/cpuset/background/cgroup.procs", "5000\n5001\n5002\n");
  put("/proc/5000/cmdline", "com.example.game:service");
  put("/proc/5001/cmdline", "com.example.other");
  put("/proc/5001/oom_score_adj", "900\n");
  put("/proc/5001/status", "Name:\tcom.example.other\nUid:\t10123\t10123\t10123\t10123\n");
  put("/proc/5002/cmdline", "com.android.systemui");
  put("/proc/5002/oom_score_adj", "-800\n");
  put("/proc/5002/status", "Name:\tcom.android.systemui\nUid:\t10064\t10064\t10064\t10064\n");
  check(!appsRelieve(&c), "no in-game cleanup without memory pressure");
  put("/proc/pressure/memory", "some avg10=15.00 avg60=0.00 avg300=0.00 total=500\n");
  check(appsRelieve(&c), "memory pressure triggers in-game cleanup");
  testLogHas("closing 1 background apps");
  int closes = testLogCount("closing 1 background apps");
  appsRelieve(&c);
  check(testLogCount("closing 1 background apps") == closes, "restarted app is not closed again in game on low RAM");
  appsRelieve(&c);
  appsRelieve(&c);
  check(testLogCount("closing 1 background apps") == closes, "respawning apps are not closed repeatedly");
  testLogHas("com.example.other");
  check(testLogCount("com.android.systemui") == 0, "system process with low oom_adj is left alone");
  put("/proc/pressure/memory", "some avg10=40.00 avg60=0 avg300=0 total=1\nfull avg10=20.00 avg60=0 avg300=0 total=1\n");
  check(memLevel() == 3 && !appsRelieve(&c), "critical pressure leaves reclaim to Android");
  put("/proc/pressure/memory", "some avg10=2.00 avg60=0 avg300=0 total=1\nfull avg10=1.50 avg60=0 avg300=0 total=1\n");
  check(memLevel() == 2 && appsRelieve(&c), "full memory stall triggers relief at low pressure");
  appsRelease();
  put("/proc/meminfo", "MemTotal: 3800000 kB\nMemFree: 200000 kB\nMemAvailable: 1200000 kB\nSwapTotal: 4194300 kB\nSwapFree: 1500000 kB\n");
  put("/proc/pressure/memory", "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
  check(memLowRam() && !appsRelieve(&c), "low ram leaves memory alone when enough and no pressure");
  put("/proc/meminfo", "MemTotal: 3800000 kB\nMemFree: 100000 kB\nMemAvailable: 600000 kB\nSwapTotal: 4194300 kB\nSwapFree: 1500000 kB\n");
  put("/proc/pressure/memory", "some avg10=7.00 avg60=0 avg300=0 total=0\nfull avg10=0.00 avg60=0 avg300=0 total=0\n");
  check(memLevel() == 1 && appsRelieve(&c), "low ram relief triggers at moderate pressure");
  appsRelease();
  c.plan.cleanup = 0;
  check(!appsRelieve(&c), "cleanup=0 disables in-game cleanup");
}

static void testPressureManager(void) {
  simSetup(4, 0, 0);
  c.plan.cleanup = 1;
  snprintf(c.ses.pkg, sizeof c.ses.pkg, "com.example.game");
  put("/dev/cpuset/background/cgroup.procs", "5100\n5101\n5102\n");
  put("/proc/5100/cmdline", "com.example.game:service");
  put("/proc/5101/cmdline", "com.example.cached");
  put("/proc/5101/oom_score_adj", "900\n");
  put("/proc/5101/status", "Name:\tcom.example.cached\nUid:\t10123\t10123\t10123\t10123\n");
  put("/proc/5102/cmdline", "com.android.systemui");
  put("/proc/5102/oom_score_adj", "-800\n");
  put("/proc/5102/status", "Name:\tcom.android.systemui\nUid:\t10064\t10064\t10064\t10064\n");
  put("/proc/meminfo", "MemTotal: 8000000 kB\nMemFree: 2500000 kB\nMemAvailable: 3000000 kB\nSwapTotal: 4000000 kB\nSwapFree: 3000000 kB\n");
  put("/proc/pressure/memory", "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
  put("/proc/pressure/io", "some avg10=12.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
  check(ioPressure() == 2 && memLevel() == 0 && !appsRelieve(&c), "high io pressure alone does not trigger memory sweep");
  check(appsRelieveIo(&c), "high io pressure closes cached background apps");
  testLogHas("high I/O pressure");
  testLogHas("com.example.cached");
  check(testLogCount("com.android.systemui") == 0, "systemui is never closed under io pressure");
  put("/proc/pressure/io", "some avg10=6.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
  check(ioPressure() == 1 && !appsRelieveIo(&c), "moderate io pressure waits");
  put("/proc/pressure/memory", "some avg10=40.00 avg60=0.00 avg300=0.00 total=1\nfull avg10=20.00 avg60=0.00 avg300=0.00 total=1\n");
  check(!appsRelieveIo(&c), "critical pressure leaves io relief to android");
  appsRelease();
  put("/proc/pressure/io", "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
  put("/proc/pressure/memory", "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
  put("/proc/meminfo", "MemTotal: 3800000 kB\nMemFree: 150000 kB\nMemAvailable: 900000 kB\nSwapTotal: 4194300 kB\nSwapFree: 200000 kB\n");
  check(appsRelieve(&c), "near-full swap triggers low-memory cleanup without psi");
  testLogHas("low memory");
  appsRelease();
  simSetup(4, 0, 0);
  c.plan.cleanup = 1;
  gamesSet(&c.games, "com.example.game", 1, 0, "performance", 0);
  put("/dev/cpuset/background/cgroup.procs", "5200\n");
  put("/proc/5200/cmdline", "com.example.cached2");
  put("/proc/5200/oom_score_adj", "900\n");
  put("/proc/5200/status", "Name:\tcom.example.cached2\nUid:\t10123\t10123\t10123\t10123\n");
  put("/proc/meminfo", "MemTotal: 8000000 kB\nMemFree: 2500000 kB\nMemAvailable: 3000000 kB\nSwapTotal: 4000000 kB\nSwapFree: 3000000 kB\n");
  put("/proc/pressure/memory", "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
  put("/proc/pressure/io", "some avg10=15.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
  check(runUntil(phSteady, 200), "reaches steady for pressure manager");
  for (int i = 0; i < 40; i++) simStep();
  testLogHas("high I/O pressure");
  leaveGame();
}

static int64_t feedBase;

static int feed(const char *pkg, FrameAcc *a) {
  (void)pkg;
  for (int i = 0; i < 10; i++) {
    int64_t t = feedBase + i * 16000000LL;
    if (t > a->last) {
      a->ts[a->n++] = t;
      a->last = t;
    }
  }
  return 10;
}

static void testTimelineSkipsUnseenFrames(void) {
  FrameSrc old = frameSource;
  int sec[2] = { 0 };
  double fps[2] = { 0 }, worst[2] = { 0 };
  char *text;
  simSetup(4, 0, 0);
  frameSource = feed;
  timelineStart("gap.test.game", 1000);
  feedBase = 1000000000LL;
  timelineTick("gap.test.game", 50, 3000);
  feedBase = 3000000000LL;
  timelineTick("gap.test.game", 50, 5000);
  text = timelineText();
  check(text && sscanf(text, "%d,%lf,%lf,%*[^\n] %d,%lf,%lf", &sec[0], &fps[0], &worst[0], &sec[1], &fps[1], &worst[1]) == 6,
        "two timeline points");
  check(worst[1] < 20 && fps[1] > 55, "frames the sampler missed are not reported as a drop");
  free(text);
  frameSource = old;
}

static int freezeFeed(const char *pkg, FrameAcc *a) {
  (void)pkg;
  a->ts[a->n++] = feedBase;
  a->ts[a->n++] = feedBase + 900000000LL;
  a->last = feedBase + 900000000LL;
  return 2;
}

static void testFreezeLog(void) {
  FrameSrc old = frameSource;
  simSetup(4, 0, 0);
  put("/proc/vmstat", "pswpin 10\npswpout 20\nworkingset_refault_file 5\npgmajfault 3\n");
  frameSource = freezeFeed;
  timelineStart("freeze.test.game", 1000);
  feedBase = 1000000000LL;
  timelineTick("freeze.test.game", 50, 3000);
  feedBase = 3000000000LL;
  timelineTick("freeze.test.game", 50, 5000);
  testLogHas("freeze 900 ms");
  frameSource = old;
}

#define ppm "/proc/ppm/policy_status"

static void stubScript(const char *name, const char *body) {
  char p[400];
  FILE *f;
  snprintf(p, sizeof p, "%s/%s", stubDir, name);
  f = fopen(p, "w");
  fputs(body, f);
  fclose(f);
  chmod(p, 0755);
}

static void thermalStubs(void) {
  stubScript("dumpsys", "#!/bin/sh\n[ \"$1\" = thermalservice ] || exit 1\nif [ -f \"$JXROOT/override\" ]; then\n"
             "printf 'IsStatusOverride: true\\nThermal Status: %s\\n' \"$(cat \"$JXROOT/override\")\"\n"
             "else\nprintf 'IsStatusOverride: false\\nThermal Status: 1\\n'\nfi\n");
  stubScript("cmd", "#!/bin/sh\nif [ \"$1\" != thermalservice ]; then exit 0; fi\n"
             "if [ \"$2\" = reset ]; then rm -f \"$JXROOT/override\"; else echo \"$3\" > \"$JXROOT/override\"; fi\n");
}

static void testSessionThrottleToggle(void) {
  simSetup(4, 0, 0);
  socNodes();
  thermalStubs();
  put(ppm, "[3] PPM_POLICY_THERMAL: enabled\n");
  gamesSet(&c.games, "com.example.game", 1, 0, "performance", 1);
  check(runUntil(phSteady, 200) && c.ses.ver == vsMax, "performance applies without frame data");
  textIs(eara, "0");
  textIs(svcProp, "stopped");
  textIs("/override", "0");
  put(ppm, "[3] PPM_POLICY_THERMAL: enabled\n");
  for (int i = 0; i < 6; i++) simStep();
  textIs(ppm, "3 0");
  put("/sys/class/thermal/thermal_zone0/temp", "92000");
  for (int i = 0; i < 6; i++) simStep();
  check(!c.ses.lockout && engGroupActive(&c.eng, gSoc), "no SoC temperature back-off while toggle is on");
  put("/sys/class/thermal/thermal_zone0/temp", "45000");
  put("/sys/class/power_supply/battery/temp", "450");
  simStep();
  check(engGroupActive(&c.eng, gThermal) && engGroupActive(&c.eng, gSoc), "44 C guard yields to Cutoff while toggle is on");
  put("/sys/class/power_supply/battery/temp", "330");
  gamesSet(&c.games, "com.example.game", 1, 0, "performance", 0);
  simStep();
  textIs(eara, "1");
  textIs(svcProp, "running");
  gamesSet(&c.games, "com.example.game", 1, 0, "performance", 1);
  simStep();
  textIs(svcProp, "stopped");
  put("/sys/class/power_supply/battery/temp", "470");
  simStep();
  textIs(eara, "1");
  textIs(svcProp, "running");
  textIs("/override", "");
  check(c.ses.cutoff && !engGroupActive(&c.eng, gThermal), "Cutoff latches at 47 C");
  testLogHas("Cutoff");
  leaveGame();
  simSetup(4, 0, 0);
  socNodes();
  gamesSet(&c.games, "com.example.game", 0, 0, "balanced", 1);
  for (int i = 0; i < 4; i++) simStep();
  textIs(svcProp, "stopped");
  {
    Engine after;
    engInit(&after, journalFile, c.dev.bootId);
    check(engRecover(&after) >= 2, "crash recovery reads thermal journal");
  }
  textIs(eara, "1");
  textIs(svcProp, "running");
  c.eng.n = 0;
  leaveGame();
  gamesLoad(&c.games, gamesFile);
  check(gamesFind(&c.games, "com.example.game")->thermal == 1, "thermal choice persisted");
  {
    char p[400];
    snprintf(p, sizeof p, "%s/dumpsys", stubDir);
    unlink(p);
  }
}

static void callsHave(const char *needle, const char *msg) {
  char p[400], b[4096] = "";
  snprintf(p, sizeof p, "%s/lat/calls", parent);
  if (fsReadReal(p, b, sizeof b) < 0) b[0] = 0;
  check(strstr(b, needle) != NULL, msg);
}

static void testCompat(void) {
  static Wr w[maxWrites];
  static FrameAcc acc;
  FrameStats st;
  char why[96], p[700], d[200];
  unsigned bins[histBins], total;
  int n;
  static const char dump[] =
    "SurfaceFlinger TimeStats:\ntotalFrames = 9\n\n"
    "layerName = Background for SurfaceView[com.example.game/x]#0\npresent2present histogram is as below:\n16ms=99\n"
    "layerName = SurfaceView[com.example.game/com.example.game.MainActivity]@0(BLAST)#7\npackageName = com.example.game\n"
    "totalFrames = 300\naverageFPS = 59.800\npresent2present histogram is as below:\n16ms=150 17ms=120 33ms=20 50ms=10\n"
    "layerName = com.android.systemui\npresent2present histogram is as below:\n16ms=999\n";

  fixture(1);
  snprintf(d, sizeof d, "/sys/devices/system/cpu/cpufreq/policy0/sugov_ext");
  snprintf(p, sizeof p, "%s/up_rate_limit_us", d); put(p, "4000");
  put("/sys/devices/system/cpu/cpufreq/policy4/sugov_ext/rate_limit_us", "4000");
  ctxInit(&c);
  twProbe(&c);
  check(c.supported[gCpuRate], "sugov_ext tunables are found");
  n = twPlan(&c, gCpuRate, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 2 && strstr(w[0].path, "policy0/sugov_ext/up_rate_limit_us") && strstr(w[1].path, "policy4/sugov_ext/rate_limit_us"),
        "rate limit planned on the sugov_ext files");
  fixture(1);
  put("/sys/devices/system/cpu/cpufreq/policy0/sugov_ext/hispeed_load", "90");
  ctxInit(&c);
  twProbe(&c);
  check(!c.supported[gCpuRate] && strstr(c.why[gCpuRate], "found: hispeed_load"), "unsupported reason lists the tunables that exist");
  fixture(1);
  ctxInit(&c);
  twProbe(&c);
  check(!c.supported[gCpuRate] && strstr(c.why[gCpuRate], "no tunables directory"), "unsupported reason says the directory is missing");

  fixture(0);
  snprintf(p, sizeof p, "%s/sys/block/sda/queue/read_ahead_kb", root);
  unlink(p);
  mkdir(p, 0755);
  ctxInit(&c);
  twProbe(&c);
  check(!c.supported[gIoReadAhead] && strstr(c.why[gIoReadAhead], "sda read_ahead_kb not writable"), "read-ahead reason names the device");
  put("/sys/block/sda/dev", "8:0");
  put("/sys/class/bdi/8:0/read_ahead_kb", "128");
  ctxInit(&c);
  twProbe(&c);
  check(c.supported[gIoReadAhead], "read-ahead falls back to the bdi node");
  n = twPlan(&c, gIoReadAhead, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].path, "/sys/class/bdi/8:0/read_ahead_kb") && !strcmp(w[0].val, "32"), "read-ahead planned on the bdi node");

  fixture(1);
  for (int i = 0; i < 300; i++) {
    char f[96];
    snprintf(f, sizeof f, "/sys/class/thermal/cooling_device%d/type", i);
    put(f, "x");
  }
  ctxInit(&c);
  check(c.therm.nCpu == 1 && c.therm.nGpu == 1 && !c.therm.cpuShared && !c.therm.gpuShared, "thermal zones found among hundreds of entries");
  fixture(1);
  snprintf(p, sizeof p, "%s/sys/class/thermal/thermal_zone0/type", root);
  unlink(p);
  snprintf(p, sizeof p, "%s/sys/class/thermal/thermal_zone1/type", root);
  unlink(p);
  put("/sys/class/thermal/thermal_zone2/type", "mtktsAP");
  put("/sys/class/thermal/thermal_zone2/temp", "50000");
  ctxInit(&c);
  check(c.therm.cpuShared && c.therm.gpuShared && fabs(thermCpu(&c.therm) - 50) < 0.01 && fabs(thermGpu(&c.therm) - 50) < 0.01,
        "SoC sensor stands in for missing CPU and GPU zones and is flagged shared");
  fixture(1);
  put("/props/ro.soc.manufacturer", "");
  put("/props/ro.soc.model", "");
  put("/props/ro.board.platform", "board1");
  put("/props/ro.hardware", "board1");
  put("/proc/cpuinfo", "processor\t: 0\nHardware\t: MT6769V/CZ\n");
  ctxInit(&c);
  check(c.dev.soc == socMediatek, "cpuinfo Hardware line identifies the SoC when properties do not");

  check(frameParseTimeStats(dump, "com.example.game", bins, histBins, &total) == 1 && total == 300 && bins[16] == 150 && bins[33] == 20,
        "timestats parser picks the game layer and skips background layers");
  check(frameParseTimeStats(dump, "com.other.app", bins, histBins, &total) == 0 && total == 0, "timestats parser finds nothing for another package");
  frameAccReset(&acc);
  frameParseTimeStats(dump, "com.example.game", acc.hist, histBins, &acc.histTotal);
  acc.histStart = 1000;
  acc.histEnd = 6000;
  frameStatsCompute(&acc, &st);
  check(st.ok && fabs(st.fps - 60) < 0.01 && st.p50 == 16 && st.p95 == 33 && fabs(st.jankPct - 10) < 0.01 && fabs(st.bigJankPct - 3.333) < 0.01,
        "histogram stats");

  frameSource = frameSampleSf;
  zenStub();
  snprintf(p, sizeof p, "%s/dumpsys", stubDir);
  {
    FILE *f = fopen(p, "w");
    fputs("#!/bin/sh\necho \"$@\" >> \"$LATDIR/calls\"\n"
          "case \"$2\" in\n"
          "--list) printf 'SurfaceView[com.example.game/com.example.game.MainActivity]@0(BLAST)#7\\n' ;;\n"
          "--timestats) [ \"$3\" = -dump ] && cat \"$LATDIR/ts.txt\" ;;\n"
          "esac\nexit 0\n", f);
    fclose(f);
    chmod(p, 0755);
    snprintf(p, sizeof p, "%s/lat/ts.txt", parent);
    f = fopen(p, "w");
    fputs(dump, f);
    fclose(f);
    snprintf(p, sizeof p, "%s/lat/calls", parent);
    unlink(p);
  }
  frameSessionReset();
  frameAccReset(&acc);
  frameBegin(&acc);
  check(acc.mode == 0 && !strcmp(frameModeName(), "latency"), "latency is the first source");
  check(frameSampleSf("com.example.game", &acc) < 0 && acc.n == 0, "latency without rows gives no frames");
  frameEnd("com.example.game", &acc);
  check(!strcmp(frameModeName(), "timestats"), "an empty latency window switches to timestats");
  frameAccReset(&acc);
  clockSet(1000);
  frameBegin(&acc);
  check(acc.mode == 1, "timestats window armed");
  callsHave("--timestats -clear -enable", "timestats is cleared and enabled at window start");
  check(frameSampleSf("com.example.game", &acc) < 0, "no per tick sampling in timestats mode");
  clockSet(6000);
  frameEnd("com.example.game", &acc);
  clockSet(0);
  frameStatsCompute(&acc, &st);
  check(st.ok && fabs(st.fps - 60) < 0.01 && !strcmp(frameModeName(), "timestats"), "timestats window yields frame stats");
  frameSessionEnd();
  callsHave("--timestats -disable", "timestats is disabled when the session ends");
  frameSessionReset();
}

static int hasWrite(const Wr *w, int n, const char *path, const char *val) {
  for (int i = 0; i < n; i++)
    if (strstr(w[i].path, path) && (!val || !strcmp(w[i].val, val))) return 1;
  return 0;
}

static void testHardwareLimits(void) {
  static Wr w[maxWrites];
  char why[96];
  int n, over = 0;
  fixture(0);
  put("/sys/devices/system/cpu/cpufreq/policy7/scaling_available_frequencies", "3000000 2400000 1800000 1200000 600000");
  ctxInit(&c);
  check(c.topo.pol[2].freqs[0] == 600000 && c.topo.pol[2].freqs[4] == 3000000, "descending frequency tables are sorted");
  n = twPlan(&c, gCpuFloor, &c.plan.prof[0], 1u << 2, w, maxWrites, why, sizeof why);
  check(n == 1 && !strcmp(w[0].val, "1800000"), "balanced floor is the same for a descending table");
  put("/sys/devices/system/cpu/cpufreq/policy7/cpuinfo_max_freq", "2400000");
  put("/sys/devices/system/cpu/cpufreq/policy7/scaling_max_freq", "1800000");
  n = twPlan(&c, gCpuFloor, &c.plan.prof[1], 1u << 2, w, maxWrites, why, sizeof why);
  for (int i = 0; i < n; i++) over += atol(w[i].val) > 2400000;
  check(n == 2 && !over && hasWrite(w, n, "scaling_max_freq", "2400000"), "pin never exceeds the hardware limit read at write time");
  n = socPlan(&c, 2, w, maxWrites);
  over = 0;
  for (int i = 0; i < n; i++)
    if (strstr(w[i].path, "policy7/scaling_max_freq")) over += atol(w[i].val) > 2400000;
  check(!over, "governor pin raises the ceiling only to the hardware limit");
  put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/available_governors", "msm-adreno-tz performance simple_ondemand");
  put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/governor", "msm-adreno-tz");
  put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/max_freq", "600000000");
  put("/sys/class/devfreq/3d00000.qcom,kgsl-3d0/available_frequencies", "680000000 285000000 600000000");
  ctxInit(&c);
  n = twPlan(&c, gGpuFloor, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  check(hasWrite(w, n, "/governor", "performance") && hasWrite(w, n, "/max_freq", "680000000") && hasWrite(w, n, "/min_freq", "680000000"),
        "gpu performance sets governor and pins to the table top");
  put("/sys/kernel/ged/hal/total_gpu_freq_level_count", "10");
  put("/sys/kernel/ged/hal/custom_boost_gpu_freq", "9");
  put("/sys/kernel/ged/hal/custom_upbound_gpu_freq", "0");
  n = twPlan(&c, gGpuFloor, &c.plan.prof[1], ~0u, w, maxWrites, why, sizeof why);
  check(hasWrite(w, n, "custom_boost_gpu_freq", "0") && !hasWrite(w, n, "custom_upbound_gpu_freq", NULL),
        "vendor gpu boost node is raised to the top level only when it is below it");
  n = twPlan(&c, gGpuFloor, &c.plan.prof[0], ~0u, w, maxWrites, why, sizeof why);
  check(!hasWrite(w, n, "custom_boost_gpu_freq", NULL), "balanced leaves the vendor gpu boost node alone");
}

static void testUclampMax(void) {
  check(uclampEq("/dev/cpuctl/top-app/cpu.uclamp.min", "100.00", "max"), "kernel max counts as uclamp 100");
  check(!uclampEq("/dev/cpuctl/top-app/cpu.uclamp.min", "40.00", "max"), "max does not satisfy a lower uclamp target");
  check(!uclampEq("/proc/sys/vm/swappiness", "100.00", "max"), "max is only accepted for uclamp nodes");
}

static void testThermalZones(void) {
  static Wr w[maxWrites];
  int n;
  fixture(0);
  put("/sys/class/thermal/thermal_zone0/policy", "power_allocator");
  put("/sys/class/thermal/thermal_zone0/available_policies", "step_wise user_space power_allocator");
  put("/sys/class/thermal/thermal_zone1/policy", "power_allocator");
  put("/sys/class/thermal/cooling_device0/type", "thermal-cpufreq-0");
  put("/sys/class/thermal/cooling_device0/cur_state", "2");
  put("/sys/class/thermal/cooling_device1/type", "battery");
  put("/sys/class/thermal/cooling_device1/cur_state", "1");
  put("/sys/class/thermal/cooling_device2/type", "mtk-cl-kshutdown00");
  put("/sys/class/thermal/cooling_device2/cur_state", "1");
  put("/sys/class/thermal/cooling_device3/type", "thermal-devfreq-0");
  put("/sys/class/thermal/cooling_device3/cur_state", "0");
  put("/sys/class/thermal/cooling_device4/type", "gpu-throttle");
  put("/sys/class/thermal/cooling_device4/cur_state", "3");
  ctxInit(&c);
  n = socThermal(&c, w, maxWrites);
  check(hasWrite(w, n, "thermal_zone0/policy", "user_space"), "zone with user_space governor stops throttling");
  check(hasWrite(w, n, "thermal_zone1/policy", "step_wise"), "zone without user_space falls back to step_wise");
  check(hasWrite(w, n, "cooling_device0/cur_state", "0") && hasWrite(w, n, "cooling_device4/cur_state", "0"), "cpu and gpu cooling states are released");
  check(!hasWrite(w, n, "cooling_device1", NULL) && !hasWrite(w, n, "cooling_device2", NULL) && !hasWrite(w, n, "cooling_device3", NULL),
        "battery, shutdown and idle cooling devices are untouched");
}

static void testGentleCleanup(void) {
  const char *procs[][3] = {
    { "6000", "com.vivo.launcher", "900" }, { "6001", "com.google.android.inputmethod.latin", "900" },
    { "6002", "com.example.big", "950" }, { "6003", "com.example.small", "950" },
    { "6004", "com.example.mid", "950" }, { "6005", "com.example.service", "500" }
  };
  const int mb[] = { 200, 150, 300, 10, 100, 120 };
  char rel[96], list[64] = "";
  simSetup(4, 0, 0);
  c.plan.cleanup = 1;
  stubScript("cmd", "#!/bin/sh\nif [ \"$2\" = resolve-activity ]; then printf 'priority=0 match=0x1\\ncom.vivo.launcher/.Launcher\\n'; fi\n");
  stubScript("settings", "#!/bin/sh\necho com.google.android.inputmethod.latin/com.android.inputmethod.latin.LatinIME\n");
  for (int i = 0; i < 6; i++) {
    size_t at = strlen(list);
    snprintf(list + at, sizeof list - at, "%s%s", i ? "\n" : "", procs[i][0]);
  }
  put("/dev/cpuset/background/cgroup.procs", list);
  for (int i = 0; i < 6; i++) {
    snprintf(rel, sizeof rel, "/proc/%s/cmdline", procs[i][0]);
    put(rel, procs[i][1]);
    snprintf(rel, sizeof rel, "/proc/%s/oom_score_adj", procs[i][0]);
    put(rel, procs[i][2]);
    snprintf(rel, sizeof rel, "/proc/%s/status", procs[i][0]);
    put(rel, "Name:\tx\nUid:\t10123\t10123\t10123\t10123\n");
    snprintf(rel, sizeof rel, "/proc/%s/statm", procs[i][0]);
    putf(rel, "%d %d 0 0 0 0 0\n", mb[i] * 256, mb[i] * 256);
  }
  put("/proc/meminfo", "MemTotal: 2000000 kB\nMemFree: 80000 kB\nMemAvailable: 300000 kB\nSwapTotal: 1000000 kB\nSwapFree: 500000 kB\n");
  put("/proc/pressure/memory", "some avg10=7.00 avg60=0 avg300=0 total=0\nfull avg10=0.00 avg60=0 avg300=0 total=0\n");
  appsClean(&c);
  testLogHas("closing 2 background apps: com.example.big com.example.mid");
  check(testLogCount("launcher") == 0 && testLogCount("inputmethod") == 0, "home launcher and keyboard are never closed");
  check(testLogCount("com.example.small") == 0 && testLogCount("com.example.service") == 0, "tiny and in-use apps are left alone");
  appsRelieve(&c);
  check(testLogCount("closing 2 background apps") == 1, "an app closed once is not closed again in game on low RAM");
  appsRelease();
}

static void compactSetup(int withNodes) {
  char list[256] = "", rel[96];
  simSetup(4, 0, 0);
  c.plan.cleanup = 1;
  stubScript("cmd", "#!/bin/sh\nexit 0\n");
  stubScript("settings", "#!/bin/sh\nexit 0\n");
  for (int i = 0; i < 9; i++) {
    size_t at = strlen(list);
    snprintf(list + at, sizeof list - at, "%s%d", i ? "\n" : "", 7000 + i);
  }
  put("/dev/cpuset/background/cgroup.procs", list);
  for (int i = 0; i < 9; i++) {
    snprintf(rel, sizeof rel, "/proc/%d/cmdline", 7000 + i);
    putf(rel, "com.example.app%d", i);
    snprintf(rel, sizeof rel, "/proc/%d/oom_score_adj", 7000 + i);
    put(rel, "950");
    snprintf(rel, sizeof rel, "/proc/%d/status", 7000 + i);
    put(rel, "Name:\tx\nUid:\t10123\t10123\t10123\t10123\n");
    snprintf(rel, sizeof rel, "/proc/%d/statm", 7000 + i);
    putf(rel, "%d %d 0 0 0 0 0\n", (200 - i * 10) * 256, (200 - i * 10) * 256);
    if (withNodes) {
      snprintf(rel, sizeof rel, "/proc/%d/reclaim", 7000 + i);
      put(rel, "");
    }
  }
  put("/proc/meminfo", "MemTotal: 2000000 kB\nMemFree: 80000 kB\nMemAvailable: 300000 kB\nSwapTotal: 1000000 kB\nSwapFree: 500000 kB\n");
  put("/proc/pressure/memory", "some avg10=7.00 avg60=0 avg300=0 total=0\nfull avg10=0.00 avg60=0 avg300=0 total=0\n");
}

static void testCompaction(void) {
  compactSetup(1);
  appsClean(&c);
  testLogHas("closing 6 background apps");
  testLogHas("compacted 3 cached apps");
  appsRelease();
  compactSetup(0);
  appsClean(&c);
  testLogHas("per-app reclaim is not supported by this kernel");
  check(testLogCount("compacted") == 0, "no compaction without kernel support");
  appsRelease();
}

static void testFrameBackoff(void) {
  static FrameAcc acc;
  int peak = 0;
  frameAccReset(&acc);
  latencyFile("sv.txt", 0, 0);
  latencyFile("act.txt", 0, 0);
  for (int i = 0; i < 40; i++) {
    frameSampleSf("com.example.game", &acc);
    if (acc.misses > peak) peak = acc.misses;
  }
  check(acc.fails >= 4 && peak >= 12, "repeated failed layer lookups back off further");
}

static void testRealKernel(void) {
  CpuStat a, b;
  VmStat vm;
  MemInfo mi;
  IrqSnap irq;
  ThrSnap thr;
  static Proc procs[maxProcs];
  PsiSet psi;
  Blk blk;
  CpuTopo topo;
  Thermal th;
  fsSetRoot("");
  check(cpuStatRead(&a) == 0 && a.n >= 1, "real /proc/stat parsed");
  usleep(100000);
  cpuStatRead(&b);
  check(b.total[0] >= a.total[0], "real cpu counters monotonic");
  check(vmRead(&vm) == 1, "real /proc/vmstat parsed");
  check(memInfoRead(&mi) && mi.totalKb > 0, "real /proc/meminfo parsed");
  check(irqRead(&irq) == 1 && irq.nCpu >= 1, "real /proc/interrupts parsed");
  check(thrRead((int)getpid(), &thr) >= 1 && thr.t[0].cpu >= 0, "real thread stat parsed");
  check(procScan(procs, maxProcs) >= 1, "real process scan");
  printf("info: real kernel pressure files: %d of 3\n", psiRead(&psi));
  printf("info: real kernel block devices: %d, cpufreq policies: %d, thermal sources: %d\n", ioDiscover(&blk),
         cpuDiscover(&topo), thermDiscover(&th));
  fsSetRoot(root);
}

int main(void) {
  snprintf(parent, sizeof parent, "/tmp/jxtests.XXXXXX");
  if (!mkdtemp(parent)) return 2;
  testClassifyAndDevices();
  testProbe();
  testPlanners();
  testFrames();
  testEngine();
  testDnd();
  testFrameSampler();
  testBottlenecks();
  testVerdict();
  testConfig();
  testForeground();
  testJson();
  testSessionImprove();
  testSessionRegress();
  testSessionNoFrames();
  testSessionTargetMet();
  testSessionMax();
  testSessionIdleSample();
  testSessionThermal();
  testSessionThermalSoft();
  testClampAndRelease();
  testSessionDnd();
  testSessionConfigChange();
  testSessionNoPlan();
  testWrappedLayers();
  testSessionSoc();
  testSessionBalancedDirect();
  testSchedulerScenarios();
  testBatteryProtectRestore();
  testBackgroundAndTimeline();
  testMemoryRelief();
  testPressureManager();
  testTimelineSkipsUnseenFrames();
  testFreezeLog();
  testSessionThrottleToggle();
  testCompat();
  testHardwareLimits();
  testUclampMax();
  testThermalZones();
  testGentleCleanup();
  testCompaction();
  testFrameBackoff();
  testRealKernel();
  printf("%d checks, %d failures\n", checks, fails);
  {
    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf %s", parent);
    if (system(cmd)) printf("cleanup failed\n");
  }
  return fails ? 1 : 0;
}
