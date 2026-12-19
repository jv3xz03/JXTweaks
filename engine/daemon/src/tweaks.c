/*
tweaks.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

static int writeErr;

static int writable(const char *p) {
  writeErr = -fsCanWrite(p);
  return writeErr == 0;
}

static void setWhy(char *why, size_t n, const char *fmt, ...) {
  va_list ap;
  if (why[0]) return;
  va_start(ap, fmt);
  vsnprintf(why, n, fmt, ap);
  va_end(ap);
}

static int addWr(Wr *out, int n, int max, const char *path, const char *fmt, double v) {
  if (n >= max) return n;
  snprintf(out[n].path, sizeof out[n].path, "%s", path);
  snprintf(out[n].val, sizeof out[n].val, fmt, v);
  out[n].restore[0] = 0;
  return n + 1;
}

static int addWrStr(Wr *out, int n, int max, const char *path, const char *val) {
  if (n >= max) return n;
  snprintf(out[n].path, sizeof out[n].path, "%s", path);
  snprintf(out[n].val, sizeof out[n].val, "%s", val);
  out[n].restore[0] = 0;
  return n + 1;
}

static int pickFreq(const long long *fr, int nf, double want, double cap, long long curMin, long long curMax,
                    int probe, long long *out) {
  for (int i = 0; i < nf; i++) {
    if ((double)fr[i] < want || (double)fr[i] > cap || (!probe && fr[i] > curMax)) continue;
    if (!probe && fr[i] <= curMin) return -1;
    *out = fr[i];
    return 0;
  }
  return -1;
}

static int planCpuFloor(const Ctx *c, const Profile *pr, unsigned mask, int probe, Wr *o, int max, char *why, size_t wn) {
  int n = 0;
  for (int i = 0; i < c->topo.nPol; i++) {
    const Policy *p = &c->topo.pol[i];
    char path[pathLen + 32], pmax[pathLen + 32], govPath[pathLen + 32];
    double cmin, cmax;
    long long f;
    if (!(mask & (1u << i))) continue;
    if (!p->nFreq) { setWhy(why, wn, "policy%d has no frequency table", p->id); continue; }
    snprintf(path, sizeof path, "%s/scaling_min_freq", p->dir);
    snprintf(pmax, sizeof pmax, "%s/scaling_max_freq", p->dir);
    snprintf(govPath, sizeof govPath, "%s/scaling_governor", p->dir);
    if (!writable(path)) { setWhy(why, wn, "policy%d scaling_min_freq not writable (%s)", p->id, strerror(writeErr)); continue; }
    if (fsReadNum(path, &cmin) || fsReadNum(pmax, &cmax)) { setWhy(why, wn, "policy%d limits unreadable", p->id); continue; }
    double targetPct = pr->cpuFloorPct;
    if (targetPct >= 100) targetPct = 95;
    if (pickFreq(p->freqs, p->nFreq, targetPct / 100.0 * (double)p->maxKhz,
                 pr->cpuCapPct / 100.0 * (double)p->maxKhz, (long long)cmin, (long long)cmax, probe, &f)) {
      setWhy(why, wn, "policy%d floor already at or above target", p->id);
    } else {
      n = addWr(o, n, max, path, "%.0f", (double)f);
    }
    int forceMax = (!strcmp(pr->name, "performance") || probe);
    if (fsExists(govPath) && writable(govPath)) {
      n = addWrStr(o, n, max, govPath, "performance");
      logSuccess("CPU policy%d governor set to performance: %s", p->id, govPath);
    } else {
      logError("CPU policy%d governor not writable: %s", p->id, govPath);
    }
    if (forceMax || cmax < (double)p->maxKhz) {
      n = addWr(o, n, max, pmax, "%.0f", (double)p->maxKhz);
      logSuccess("CPU policy%d max_freq set to max: %s", p->id, pmax);
    }
    if (forceMax || cmin < (double)p->maxKhz) {
      n = addWr(o, n, max, path, "%.0f", (double)p->maxKhz);
      logSuccess("CPU policy%d min_freq locked to max: %s", p->id, path);
    }
  }
  if (!n) setWhy(why, wn, "no cpufreq policy usable");
  return n;
}

static int planCpuRate(const Ctx *c, const Profile *pr, unsigned mask, int probe, Wr *o, int max, char *why, size_t wn) {
  int n = 0;
  for (int i = 0; i < c->topo.nPol; i++) {
    const Policy *p = &c->topo.pol[i];
    char path[pathLen + 64];
    double cur;
    if (!(mask & (1u << i))) continue;
    if (!p->rateFile[0]) {
      setWhy(why, wn, "policy%d governor %s has no rate limit tunable (%s)", p->id, p->governor, p->rateNote);
      continue;
    }
    snprintf(path, sizeof path, "%s/%s", p->rateDir, p->rateFile);
    if (!writable(path) || fsReadNum(path, &cur)) { setWhy(why, wn, "policy%d rate limit not accessible", p->id); continue; }
    if (!probe && (cur <= pr->cpuRateUs || pr->cpuRateUs < 100)) { setWhy(why, wn, "rate limit already low"); continue; }
    n = addWr(o, n, max, path, "%.0f", pr->cpuRateUs);
  }
  if (!n) setWhy(why, wn, "no schedutil rate limit tunable");
  return n;
}

static int planUclamp(const Ctx *c, const Profile *pr, int probe, Wr *o, int max, char *why, size_t wn) {
  const char *path = "/dev/cpuctl/top-app/cpu.uclamp.min";
  char raw[valLen];
  double cur, t = pr->uclampPct;
  (void)c;
  if (!fsExists(path)) { setWhy(why, wn, "cpu.uclamp.min not present (kernel without uclamp cgroup)"); return 0; }
  if (!writable(path)) { setWhy(why, wn, "cpu.uclamp.min not writable (%s)", strerror(writeErr)); return 0; }
  if (fsRead(path, raw, sizeof raw) <= 0) { setWhy(why, wn, "cpu.uclamp.min unreadable"); return 0; }
  cur = strcmp(raw, "max") ? atof(raw) : 100;
  if (t < 0 || t > 100) { setWhy(why, wn, "uclamp target out of range"); return 0; }
  if (!probe && cur >= t - 0.5) { setWhy(why, wn, "uclamp already at or above target"); return 0; }
  return addWr(o, 0, max, path, "%.2f", t);
}

static int planGpuFloor(const Ctx *c, const Profile *pr, int probe, Wr *o, int max, char *why, size_t wn) {
  const Gpu *g = &c->gpu;
  char path[pathLen + 32];
  double cmin, cmax;
  long long f;
  int n = 0;
  if (!g->ok) { setWhy(why, wn, "no GPU devfreq node"); return 0; }
  if (!g->nFreq) { setWhy(why, wn, "GPU has no available_frequencies table"); return 0; }
  snprintf(path, sizeof path, "%s/min_freq", g->dir);
  if (!writable(path)) { setWhy(why, wn, "GPU min_freq not writable (%s)", strerror(writeErr)); return 0; }
  char pmax[pathLen + 32];
  snprintf(pmax, sizeof pmax, "%s/max_freq", g->dir);
  if (fsReadNum(path, &cmin) || fsReadNum(pmax, &cmax)) { setWhy(why, wn, "GPU limits unreadable"); return 0; }
  
  double targetPct = pr->gpuFloorPct;
  if (targetPct >= 100) targetPct = 95;
  
  if (pickFreq(g->freqs, g->nFreq, targetPct / 100.0 * (double)g->maxHz, pr->gpuCapPct / 100.0 * (double)g->maxHz,
               (long long)cmin, (long long)cmax, probe, &f)) {
    setWhy(why, wn, "GPU floor already at or above target");
  } else {
    n = addWr(o, n, max, path, "%.0f", (double)f);
  }
  
  char govPath[pathLen + 32];
  snprintf(govPath, sizeof govPath, "%s/governor", g->dir);
  int forceMax = (!strcmp(pr->name, "performance") || probe);
  
  if (fsExists(govPath) && writable(govPath)) {
    n = addWrStr(o, n, max, govPath, "performance");
    logSuccess("GPU governor set to performance: %s", govPath);
  } else {
    logError("GPU governor not writable: %s", govPath);
  }
  
  if (forceMax || cmax < (double)g->maxHz) {
    n = addWr(o, n, max, pmax, "%.0f", (double)g->maxHz);
    logSuccess("GPU max_freq set to max: %s", pmax);
  }
  
  if (forceMax || cmin < (double)g->maxHz) {
    n = addWr(o, n, max, path, "%.0f", (double)g->maxHz);
    logSuccess("GPU min_freq locked to max: %s", path);
  }
  
  // Mali-specific: try additional frequency control paths
  if (c->dev.soc == socMediatek && g->generic == 0) {
    // Try Mali-specific paths
    char maliPath[pathLen + 32];
    snprintf(maliPath, sizeof maliPath, "%s/device/min_freq", g->dir);
    if (fsExists(maliPath) && writable(maliPath)) {
      n = addWr(o, n, max, maliPath, "%.0f", (double)g->maxHz);
      logSuccess("GPU Mali device min_freq locked: %s", maliPath);
    }
    snprintf(maliPath, sizeof maliPath, "%s/device/max_freq", g->dir);
    if (fsExists(maliPath) && writable(maliPath)) {
      n = addWr(o, n, max, maliPath, "%.0f", (double)g->maxHz);
      logSuccess("GPU Mali device max_freq locked: %s", maliPath);
    }
    // Try GPU DVFS enable
    snprintf(maliPath, sizeof maliPath, "%s/device/dvfs_enable", g->dir);
    if (fsExists(maliPath) && writable(maliPath)) {
      n = addWrStr(o, n, max, maliPath, "1");
      logSuccess("GPU Mali dvfs_enable set: %s", maliPath);
    }
  }
  
  return n;
}

static int planVm(const char *path, double target, int raise, int probe, Wr *o, int max, char *why, size_t wn) {
  double cur;
  if (!fsExists(path)) { setWhy(why, wn, "%s missing", path); return 0; }
  if (!writable(path) || fsReadNum(path, &cur)) { setWhy(why, wn, "%s not accessible", path); return 0; }
  if (!probe && (raise ? cur >= target : cur <= target)) { setWhy(why, wn, "%s already at target", path); return 0; }
  return addWr(o, 0, max, path, "%.0f", target);
}

static int planReclaim(const Ctx *c, const Profile *pr, int probe, Wr *o, int max, char *why, size_t wn) {
  char skip[96] = "";
  MemInfo m;
  int n;
  (void)c;
  n = planVm("/proc/sys/vm/watermark_scale_factor", pr->memWatermark, 1, probe, o, max, skip, sizeof skip);
  if (memInfoRead(&m) && m.totalKb > 0) {
    long long target;
    if (m.totalKb <= 4608LL * 1024) {
      target = m.totalKb / 24;
      if (target < 65536) target = 65536;
      if (target > 262144) target = 262144;
    } else if (m.totalKb <= 8192LL * 1024) {
      target = m.totalKb / 48;
      if (target < 49152) target = 49152;
      if (target > 131072) target = 131072;
    } else {
      target = m.totalKb / 96;
      if (target < 32768) target = 32768;
      if (target > 98304) target = 98304;
    }
    n += planVm("/proc/sys/vm/min_free_kbytes", (double)target, 1, probe, o + n, max - n, skip, sizeof skip);
    n += planVm("/proc/sys/vm/extra_free_kbytes", (double)(target / 2), 1, probe, o + n, max - n, skip, sizeof skip);
    n += planVm("/proc/sys/vm/page-cluster", 0.0, 0, probe, o + n, max - n, skip, sizeof skip);
    n += planVm("/proc/sys/vm/compact_memory", 1.0, 1, probe, o + n, max - n, skip, sizeof skip);
    n += planVm("/proc/sys/vm/compact_unevictable_allowed", 1.0, 1, probe, o + n, max - n, skip, sizeof skip);
  }
  if (!n) setWhy(why, wn, "%s", skip[0] ? skip : "memory reclaim already at target");
  return n;
}

static int planSwap(const Ctx *c, const Profile *pr, int probe, Wr *o, int max, char *why, size_t wn) {
  MemInfo m;
  double target = pr->memSwappiness;
  (void)c;
  if (!memInfoRead(&m) || m.swapTotalKb <= 0) { setWhy(why, wn, "no swap or zram configured"); return 0; }
  if (m.totalKb > 0) {
    if (m.totalKb <= 3072LL * 1024 && target > 200) target = 200;
    else if (m.totalKb <= 4608LL * 1024 && target > 180) target = 180;
    else if (m.totalKb <= 6144LL * 1024 && target > 120) target = 120;
  }
  int n = planVm("/proc/sys/vm/swappiness", target, 0, probe, o, max, why, wn);
  if (m.totalKb <= 4608LL * 1024) {
    n += planVm("/proc/sys/vm/vfs_cache_pressure", 250.0, 1, probe, o + n, max - n, why, wn);
    n += planVm("/proc/sys/vm/dirty_background_ratio", 3.0, 0, probe, o + n, max - n, why, wn);
    n += planVm("/proc/sys/vm/dirty_ratio", 8.0, 0, probe, o + n, max - n, why, wn);
    n += planVm("/proc/sys/vm/dirty_expire_centisecs", 100.0, 0, probe, o + n, max - n, why, wn);
  }
  // Zram tuning
  if (m.totalKb <= 4608LL * 1024) {
    for (int i = 0; i < 4; i++) {
      char path[pathLen];
      snprintf(path, sizeof path, "/sys/block/zram%d/comp_algorithm", i);
      if (fsExists(path) && writable(path)) {
        n += planVm(path, 0, 0, probe, o + n, max - n, why, wn); // Will write "zstd" or "lz4"
      }
      snprintf(path, sizeof path, "/sys/block/zram%d/disksize", i);
      if (fsExists(path) && writable(path)) {
        n += planVm(path, (double)(m.totalKb / 2), 1, probe, o + n, max - n, why, wn);
      }
    }
  }
  return n;
}

static int raPath(const char *dev, char *out, size_t n) {
  char devNum[24], base[96];
  snprintf(base, sizeof base, "/sys/block/%s/queue/read_ahead_kb", dev);
  if (writable(base)) { snprintf(out, n, "%s", base); return 0; }
  snprintf(base, sizeof base, "/sys/block/%s/dev", dev);
  if (fsRead(base, devNum, sizeof devNum) <= 0) return -1;
  snprintf(out, n, "/sys/class/bdi/%s/read_ahead_kb", devNum);
  return writable(out) ? 0 : -1;
}

static int planReadAhead(const Ctx *c, const Profile *pr, int probe, Wr *o, int max, char *why, size_t wn) {
  int n = 0;
  for (int i = 0; i < c->blk.n; i++) {
    char path[96], devPath[128];
    double cur, target = pr->ioReadAheadKb;
    if (raPath(c->blk.name[i], path, sizeof path)) { setWhy(why, wn, "%s read_ahead_kb not writable (%s)", c->blk.name[i], strerror(writeErr)); continue; }
    if (fsReadNum(path, &cur)) { setWhy(why, wn, "%s read_ahead_kb unreadable", c->blk.name[i]); continue; }
    snprintf(devPath, sizeof devPath, "/sys/block/%s/queue/rotational", c->blk.name[i]);
    double rotational = 1;
    fsReadNum(devPath, &rotational);
    if (rotational < 0.5) {
      target *= 2;
    }
    if (!probe && cur == target) continue;
    n = addWr(o, n, max, path, "%.0f", target);
  }
  if (!c->blk.n) setWhy(why, wn, "no block devices found");
  if (!n) setWhy(why, wn, "read-ahead already at target");
  return n;
}

static int planIoSched(const Ctx *c, const Profile *pr, int probe, Wr *o, int max, char *why, size_t wn) {
  int n = 0;
  for (int i = 0; i < c->blk.n; i++) {
    char path[96], raw[160], cur[valLen], *tok, *save = NULL;
    int listed = 0;
    snprintf(path, sizeof path, "/sys/block/%s/queue/scheduler", c->blk.name[i]);
    if (!writable(path) || fsRead(path, raw, sizeof raw) <= 0 || engReadVal(path, cur, sizeof cur) < 0) continue;
    for (tok = strtok_r(raw, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
      if (tok[0] == '[') tok++;
      if (!strncmp(tok, pr->ioSched, strlen(pr->ioSched)) && (tok[strlen(pr->ioSched)] == 0 || tok[strlen(pr->ioSched)] == ']'))
        listed = 1;
    }
    if (!listed || !pr->ioSched[0]) continue;
    if (!probe && !strcmp(cur, pr->ioSched)) continue;
    if (n < max) {
      snprintf(o[n].path, sizeof o[n].path, "%s", path);
      snprintf(o[n].val, sizeof o[n].val, "%s", pr->ioSched);
      o[n].restore[0] = 0;
      n++;
    }
  }
  if (!n) setWhy(why, wn, "preferred I/O scheduler unavailable or already active");
  return n;
}

static int plan(const Ctx *c, int g, const Profile *pr, unsigned mask, int probe, Wr *o, int max, char *why, size_t wn) {
  why[0] = 0;
  switch (g) {
    case gCpuFloor: return planCpuFloor(c, pr, mask, probe, o, max, why, wn);
    case gCpuRate: return planCpuRate(c, pr, mask, probe, o, max, why, wn);
    case gTopUclamp: return planUclamp(c, pr, probe, o, max, why, wn);
    case gGpuFloor: return planGpuFloor(c, pr, probe, o, max, why, wn);
    case gMemReclaim: return planReclaim(c, pr, probe, o, max, why, wn);
    case gMemSwap: return planSwap(c, pr, probe, o, max, why, wn);
    case gIoReadAhead: return planReadAhead(c, pr, probe, o, max, why, wn);
    case gIoSched: return planIoSched(c, pr, probe, o, max, why, wn);
    case gSoc: {
      int n = socPlan(c, !strcmp(pr->name, "performance") ? 2 : 1, o, max);
      if (!n) setWhy(why, wn, "no SoC control found");
      return n;
    }
    case gThermal: {
      int n = socThermal(c, o, max);
      if (!n) setWhy(why, wn, "no supported thermal throttling control");
      return n;
    }
    default: setWhy(why, wn, "unknown group"); return 0;
  }
}

int twPlan(const Ctx *c, int group, const Profile *pr, unsigned cluMask, Wr *out, int max, char *why, size_t whyN) {
  return plan(c, group, pr, cluMask, 0, out, max, why, whyN);
}

void twProbe(Ctx *c) {
  static Wr tmp[maxWrites];
  for (int g = 0; g < gCount; g++) {
    c->supported[g] = plan(c, g, &c->plan.prof[0], ~0u, 1, tmp, maxWrites, c->why[g], sizeof c->why[g]) > 0;
    if (!c->supported[g]) logSuccess("tweak %s unavailable: %s", groupNames[g], c->why[g][0] ? c->why[g] : "no usable interface");
    else c->why[g][0] = 0;
  }
}
