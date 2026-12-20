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

static int addStr(Wr *out, int n, int max, const char *path, const char *val) {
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
    char path[pathLen + 32], pmax[pathLen + 32];
    double cmin, cmax, top;
    long long f;
    if (!(mask & (1u << i))) continue;
    if (!p->nFreq) { setWhy(why, wn, "policy%d has no frequency table", p->id); continue; }
    snprintf(path, sizeof path, "%s/scaling_min_freq", p->dir);
    snprintf(pmax, sizeof pmax, "%s/scaling_max_freq", p->dir);
    if (!writable(path)) { setWhy(why, wn, "policy%d scaling_min_freq not writable (%s)", p->id, strerror(writeErr)); continue; }
    if (fsReadNum(path, &cmin) || fsReadNum(pmax, &cmax)) { setWhy(why, wn, "policy%d limits unreadable", p->id); continue; }
    top = (double)cpuTopKhz(p);
    if (pr->cpuFloorPct >= 100) {
      int had = n;
      if (probe || cmax < top) n = addWr(o, n, max, pmax, "%.0f", top);
      if (probe || cmin < top) n = addWr(o, n, max, path, "%.0f", top);
      if (n == had) setWhy(why, wn, "policy%d already pinned at max", p->id);
      continue;
    }
    if (pickFreq(p->freqs, p->nFreq, pr->cpuFloorPct / 100.0 * top, pr->cpuCapPct / 100.0 * top,
                 (long long)cmin, (long long)cmax, probe, &f)) {
      setWhy(why, wn, "policy%d floor already at or above target", p->id);
      continue;
    }
    n = addWr(o, n, max, path, "%.0f", (double)f);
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
  static const char *const uclampPaths[] = { "/dev/cpuctl/top-app/cpu.uclamp.min", "/sys/fs/cgroup/top-app/cpu.uclamp.min", "/dev/cpuctl/cpu.uclamp.min", NULL };
  char found[pathLen];
  const char *path = fsFindFirst(uclampPaths, found, sizeof found) ? found : uclampPaths[0];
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

static int gedDir(char *out, size_t sz) {
  static char names[64][64];
  int cnt = fsList("/sys/kernel", names, 64);
  for (int i = 0; i < cnt; i++) {
    char p[pathLen];
    snprintf(out, sz, "/sys/kernel/%s/hal", names[i]);
    snprintf(p, sizeof p, "%s/custom_boost_gpu_freq", out);
    if (fsExists(p)) return 1;
  }
  return 0;
}

static int planGed(int probe, Wr *o, int n, int max) {
  static const char *const nodes[] = { "custom_boost_gpu_freq", "custom_upbound_gpu_freq", NULL };
  char dir[pathLen - 40], path[pathLen];
  double levels, cur;
  if (!gedDir(dir, sizeof dir)) return n;
  snprintf(path, sizeof path, "%s/total_gpu_freq_level_count", dir);
  if (fsReadNum(path, &levels) || levels < 1) return n;
  for (int i = 0; nodes[i]; i++) {
    snprintf(path, sizeof path, "%s/%s", dir, nodes[i]);
    if (!writable(path) || fsReadNum(path, &cur) || (!probe && cur <= 0)) continue;
    n = addWr(o, n, max, path, "%.0f", 0.0);
  }
  return n;
}

static int planGpuFloor(const Ctx *c, const Profile *pr, int probe, Wr *o, int max, char *why, size_t wn) {
  const Gpu *g = &c->gpu;
  char path[pathLen + 32], pmax[pathLen + 32], gov[pathLen + 32], govs[160], curGov[valLen];
  double cmin, cmax, top = g->nFreq ? (double)g->freqs[g->nFreq - 1] : (double)g->maxHz;
  long long f;
  int n = 0;
  if (!g->ok) { setWhy(why, wn, "no GPU devfreq node"); return 0; }
  if (!g->nFreq) { setWhy(why, wn, "GPU has no available_frequencies table"); return 0; }
  snprintf(path, sizeof path, "%s/min_freq", g->dir);
  snprintf(pmax, sizeof pmax, "%s/max_freq", g->dir);
  if (!writable(path)) { setWhy(why, wn, "GPU min_freq not writable (%s)", strerror(writeErr)); return 0; }
  if (fsReadNum(path, &cmin) || fsReadNum(pmax, &cmax)) { setWhy(why, wn, "GPU limits unreadable"); return 0; }
  if (pr->gpuFloorPct >= 100) {
    snprintf(gov, sizeof gov, "%s/governor", g->dir);
    snprintf(pmax, sizeof pmax, "%s/available_governors", g->dir);
    if (fsRead(pmax, govs, sizeof govs) > 0 && hasText(govs, "performance") && writable(gov) && engReadVal(gov, curGov, sizeof curGov) >= 0 &&
        (probe || strcmp(curGov, "performance")))
      n = addStr(o, n, max, gov, "performance");
    snprintf(pmax, sizeof pmax, "%s/max_freq", g->dir);
    if ((probe || cmax < top) && writable(pmax)) n = addWr(o, n, max, pmax, "%.0f", top);
    if (probe || cmin < top) n = addWr(o, n, max, path, "%.0f", top);
    n = planGed(probe, o, n, max);
    if (!n) setWhy(why, wn, "GPU already pinned at max");
    return n;
  }
  if (pickFreq(g->freqs, g->nFreq, pr->gpuFloorPct / 100.0 * top, pr->gpuCapPct / 100.0 * top,
               (long long)cmin, (long long)cmax, probe, &f)) {
    setWhy(why, wn, "GPU floor already at or above target");
    return 0;
  }
  return addWr(o, 0, max, path, "%.0f", (double)f);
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
  if (memInfoRead(&m) && m.totalKb >= 3072LL * 1024 && m.totalKb <= 8192LL * 1024) {
    long long target = m.totalKb / 128;
    if (target < 12288) target = 12288;
    if (target > 32768) target = 32768;
    n += planVm("/proc/sys/vm/min_free_kbytes", (double)target, 1, probe, o + n, max - n, skip, sizeof skip);
  }
  if (!n) setWhy(why, wn, "%s", skip[0] ? skip : "memory reclaim already at target");
  return n;
}

static int planSwap(const Ctx *c, const Profile *pr, int probe, Wr *o, int max, char *why, size_t wn) {
  MemInfo m;
  double target = pr->memSwappiness;
  (void)c;
  if (!memInfoRead(&m) || m.swapTotalKb <= 0) { setWhy(why, wn, "no swap or zram configured"); return 0; }
  if (m.totalKb > 0 && m.totalKb <= 4608LL * 1024 && target > 40) target = 40;
  return planVm("/proc/sys/vm/swappiness", target, 0, probe, o, max, why, wn);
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
    char path[96];
    double cur;
    if (raPath(c->blk.name[i], path, sizeof path)) { setWhy(why, wn, "%s read_ahead_kb not writable (%s)", c->blk.name[i], strerror(writeErr)); continue; }
    if (fsReadNum(path, &cur)) { setWhy(why, wn, "%s read_ahead_kb unreadable", c->blk.name[i]); continue; }
    if (!probe && cur == pr->ioReadAheadKb) continue;
    n = addWr(o, n, max, path, "%.0f", pr->ioReadAheadKb);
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
