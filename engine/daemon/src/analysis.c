/*
analysis.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const groupNames[gCount] = {
  "cpuFloor", "cpuRate", "topUclamp", "gpuFloor", "memReclaim", "memSwap", "ioReadAhead", "ioScheduler", "socBoost", "thermalControl"
};
const char *const findingNames[fnCount] = {
  "cpuDvfsLag", "threadPlacement", "schedLatency", "gpuFreqLag", "gpuBound", "gpuSaturated", "memReclaim",
  "memSwap", "ioLatency", "ioInterference", "thermal", "irqSkew"
};

static double maxNan(double a, double b) {
  if (isnan(b)) return a;
  return isnan(a) || b > a ? b : a;
}

static void snapRead(Ctx *c, Snap *s, int pid) {
  s->t = nowMs();
  cpuStatRead(&s->cs);
  psiRead(&s->psi);
  vmRead(&s->vm);
  memset(&s->blk, 0, sizeof s->blk);
  if (c->blk.n) ioRead(c->blk.name[c->blk.primary], &s->blk);
  irqRead(&s->irq);
  thrRead(pid, &s->thr);
  for (int i = 0; i < c->topo.nPol; i++) cpuTisRead(&c->topo.pol[i], &s->tis[i]);
  s->nProcs = procScan(s->procs, maxProcs);
}

int anaWindowBegin(Ctx *c, Snap *a, WinAcc *acc) {
  memset(acc, 0, sizeof *acc);
  acc->tCpuMax = acc->tGpuMax = acc->tBatMax = NAN;
  frameAccReset(&acc->frames);
  acc->frames.last = nowMs() * 1000000LL;
  frameBegin(&acc->frames);
  snapRead(c, a, c->ses.pid);
  return 0;
}

void anaWindowTick(Ctx *c, WinAcc *acc, const char *pkg, int pid) {
  double u = gpuUtil(&c->gpu);
  long long hz = gpuCurHz(&c->gpu);
  frameSource(pkg, &acc->frames);
  if (!isnan(u)) { acc->gpuUtilSum += u; acc->gpuUtilN++; }
  if (hz > 0 && c->gpu.maxHz > 0) { acc->gpuFreqPctSum += 100.0 * (double)hz / (double)c->gpu.maxHz; acc->gpuFreqN++; }
  for (int i = 0; i < c->topo.nPol; i++) {
    long long k = cpuCurKhz(&c->topo.pol[i]);
    if (k > 0) acc->cluFreqPctSum[i] += 100.0 * (double)k / (double)c->topo.pol[i].maxKhz;
  }
  acc->cluN++;
  acc->tCpuMax = maxNan(acc->tCpuMax, thermCpu(&c->therm));
  acc->tGpuMax = maxNan(acc->tGpuMax, thermGpu(&c->therm));
  acc->tBatMax = maxNan(acc->tBatMax, thermBat(&c->therm));
  thrPlaceSample(pid, &acc->place, &c->topo);
  acc->ticks++;
}

static double stallPct(unsigned long long a, unsigned long long b, double dt, int ok) {
  return (ok && dt > 0 && b >= a) ? 100.0 * (double)(b - a) / (dt * 1e6) : NAN;
}

static double rate(unsigned long long a, unsigned long long b, double dt, int ok) {
  return (ok && dt > 0 && b >= a) ? (double)(b - a) / dt : NAN;
}

static void hotThreads(const Snap *a, const Snap *b, const WinAcc *acc, double dt, WinStats *o) {
  for (int i = 0; i < b->thr.n; i++) {
    const Thr *t = &b->thr.t[i], *p = NULL;
    double pctCpu, wait = NAN, share = NAN;
    for (int j = 0; j < a->thr.n; j++)
      if (a->thr.t[j].tid == t->tid) { p = &a->thr.t[j]; break; }
    if (!p || t->ticks < p->ticks) continue;
    pctCpu = (double)(t->ticks - p->ticks) / dt;
    if (t->slices > p->slices && t->waitNs >= p->waitNs)
      wait = (double)(t->waitNs - p->waitNs) / (double)(t->slices - p->slices) / 1000.0;
    for (int j = 0; j < acc->place.n; j++)
      if (acc->place.tid[j] == t->tid && acc->place.hits[j])
        share = (double)acc->place.big[j] / (double)acc->place.hits[j];
    for (int k = 0; k < 3; k++) {
      if (k < o->hotN && o->hot[k].cpuPct >= pctCpu) continue;
      for (int m = (o->hotN < 3 ? o->hotN : 2); m > k; m--) o->hot[m] = o->hot[m - 1];
      snprintf(o->hot[k].comm, sizeof o->hot[k].comm, "%s", t->comm);
      o->hot[k].tid = t->tid;
      o->hot[k].cpuPct = pctCpu;
      o->hot[k].waitUs = wait;
      o->hot[k].bigShare = share;
      if (o->hotN < 3) o->hotN++;
      break;
    }
  }
}

static void bgProcs(const Snap *a, const Snap *b, int pid, double dt, WinStats *o) {
  double total = 0;
  for (int i = 0; i < b->nProcs; i++) {
    const Proc *p = &b->procs[i], *q = NULL;
    double pctCpu;
    if (p->pid == pid) continue;
    for (int j = 0; j < a->nProcs; j++)
      if (a->procs[j].pid == p->pid) { q = &a->procs[j]; break; }
    if (!q || p->ticks < q->ticks) continue;
    pctCpu = (double)(p->ticks - q->ticks) / dt;
    total += pctCpu;
    for (int k = 0; k < 3; k++) {
      if (k < o->bgN && o->bg[k].cpuPct >= pctCpu) continue;
      for (int m = (o->bgN < 3 ? o->bgN : 2); m > k; m--) o->bg[m] = o->bg[m - 1];
      snprintf(o->bg[k].comm, sizeof o->bg[k].comm, "%s", p->comm);
      o->bg[k].pid = p->pid;
      o->bg[k].cpuPct = pctCpu;
      if (o->bgN < 3) o->bgN++;
      break;
    }
  }
  o->bgCpuPct = total;
}

static void irqStats(const Snap *a, const Snap *b, double dt, WinStats *o) {
  double sum = 0, mx = 0;
  int cnt = 0;
  unsigned long long best = 0;
  o->irqPerSec = NAN;
  o->irqSkew = NAN;
  if (!a->irq.ok || !b->irq.ok || dt <= 0) return;
  for (int i = 0; i < b->irq.nCpu; i++) {
    double d = b->irq.cpu[i] >= a->irq.cpu[i] ? (double)(b->irq.cpu[i] - a->irq.cpu[i]) : 0;
    sum += d;
    if (d > mx) mx = d;
    if (d > 0) cnt++;
  }
  o->irqPerSec = sum / dt;
  o->irqSkew = (cnt > 0 && sum > 0) ? mx / (sum / b->irq.nCpu) : NAN;
  for (int i = 0; i < b->irq.nIrq && i < a->irq.nIrq; i++)
    if (!strcmp(a->irq.names[i], b->irq.names[i]) && b->irq.tot[i] >= a->irq.tot[i] &&
        b->irq.tot[i] - a->irq.tot[i] > best) {
      best = b->irq.tot[i] - a->irq.tot[i];
      snprintf(o->irqTop, sizeof o->irqTop, "%s", b->irq.names[i]);
    }
}

void anaWindowEnd(Ctx *c, const Snap *a, Snap *b, WinAcc *acc, int pid, WinStats *o) {
  double dt;
  frameEnd(c->ses.pkg, &acc->frames);
  snapRead(c, b, pid);
  memset(o, 0, sizeof *o);
  dt = (double)(b->t - a->t) / 1000.0;
  o->dt = dt;
  o->nCpu = c->topo.nCpu;
  o->nClu = c->topo.nPol;
  cpuUtil(&a->cs, &b->cs, o->coreUtil);
  for (int i = 0; i < c->topo.nPol; i++) {
    const Policy *p = &c->topo.pol[i];
    double sum = 0, mx = NAN, avg;
    int cnt = 0;
    for (int k = 0; k < p->nCpu; k++) {
      double u = o->coreUtil[p->cpus[k]];
      if (isnan(u)) continue;
      sum += u;
      cnt++;
      mx = maxNan(mx, u);
    }
    o->cluUtil[i] = cnt ? sum / cnt : NAN;
    o->cluMaxCore[i] = mx;
    avg = cpuTisAvgKhz(&a->tis[i], &b->tis[i]);
    if (!isnan(avg) && p->maxKhz > 0) o->cluFreqPct[i] = 100.0 * avg / (double)p->maxKhz;
    else o->cluFreqPct[i] = acc->cluN ? acc->cluFreqPctSum[i] / acc->cluN : NAN;
    {
      char path[pathLen + 32];
      double mxk;
      snprintf(path, sizeof path, "%s/scaling_max_freq", p->dir);
      if (!fsReadNum(path, &mxk) && mxk > 0 && mxk < 0.9 * (double)p->maxKhz) o->thermalClamp++;
    }
  }
  o->cpuPsi = stallPct(a->psi.cpu.someUs, b->psi.cpu.someUs, dt, a->psi.cpu.ok && b->psi.cpu.ok);
  o->memPsiSome = stallPct(a->psi.mem.someUs, b->psi.mem.someUs, dt, a->psi.mem.ok && b->psi.mem.ok);
  o->memPsiFull = stallPct(a->psi.mem.fullUs, b->psi.mem.fullUs, dt, a->psi.mem.ok && b->psi.mem.ok);
  o->ioPsiSome = stallPct(a->psi.io.someUs, b->psi.io.someUs, dt, a->psi.io.ok && b->psi.io.ok);
  o->ioPsiFull = stallPct(a->psi.io.fullUs, b->psi.io.fullUs, dt, a->psi.io.ok && b->psi.io.ok);
  o->allocstall = rate(a->vm.allocstall, b->vm.allocstall, dt, a->vm.ok && b->vm.ok);
  o->directScan = rate(a->vm.pgscanDirect, b->vm.pgscanDirect, dt, a->vm.ok && b->vm.ok);
  o->refaults = rate(a->vm.refault, b->vm.refault, dt, a->vm.ok && b->vm.ok);
  o->swapPages = (a->vm.ok && b->vm.ok && dt > 0)
                     ? (double)(b->vm.pswpin - a->vm.pswpin + b->vm.pswpout - a->vm.pswpout) / dt
                     : NAN;
  o->ioAwaitMs = o->ioUtilPct = o->ioReadShare = o->ioIops = NAN;
  if (a->blk.ok && b->blk.ok && dt > 0) {
    double r = (double)(b->blk.rIos - a->blk.rIos), w = (double)(b->blk.wIos - a->blk.wIos);
    double ticks = (double)(b->blk.rTicks - a->blk.rTicks + b->blk.wTicks - a->blk.wTicks);
    o->ioIops = (r + w) / dt;
    o->ioAwaitMs = (r + w) > 0 ? ticks / (r + w) : 0;
    o->ioUtilPct = 100.0 * (double)(b->blk.ioTicks - a->blk.ioTicks) / (dt * 1000.0);
    o->ioReadShare = (r + w) > 0 ? r / (r + w) : 0.5;
  }
  o->gpuUtil = acc->gpuUtilN ? acc->gpuUtilSum / acc->gpuUtilN : NAN;
  o->gpuFreqPct = acc->gpuFreqN ? acc->gpuFreqPctSum / acc->gpuFreqN : NAN;
  o->tCpu = acc->tCpuMax;
  o->tGpu = acc->tGpuMax;
  o->tBat = acc->tBatMax;
  hotThreads(a, b, acc, dt, o);
  bgProcs(a, b, pid, dt, o);
  irqStats(a, b, dt, o);
  frameStatsCompute(&acc->frames, &o->fr);
  if (!isnan(o->gpuUtil) && o->gpuUtil < 1.0 && o->fr.ok && o->fr.fps >= 20) {
    o->gpuUtil = NAN;
    c->gpu.doubt = 1;
  }
}

static double m2(double x, double y) {
  if (isnan(x)) return y;
  if (isnan(y)) return x;
  return (x + y) / 2;
}

void anaMean(const WinStats *a, const WinStats *b, WinStats *o) {
  *o = *b;
  o->dt = a->dt + b->dt;
  for (int i = 0; i < maxCpus; i++) o->coreUtil[i] = m2(a->coreUtil[i], b->coreUtil[i]);
  for (int i = 0; i < maxPolicies; i++) {
    o->cluUtil[i] = m2(a->cluUtil[i], b->cluUtil[i]);
    o->cluMaxCore[i] = m2(a->cluMaxCore[i], b->cluMaxCore[i]);
    o->cluFreqPct[i] = m2(a->cluFreqPct[i], b->cluFreqPct[i]);
  }
  o->cpuPsi = m2(a->cpuPsi, b->cpuPsi);
  o->memPsiSome = m2(a->memPsiSome, b->memPsiSome);
  o->memPsiFull = m2(a->memPsiFull, b->memPsiFull);
  o->ioPsiSome = m2(a->ioPsiSome, b->ioPsiSome);
  o->ioPsiFull = m2(a->ioPsiFull, b->ioPsiFull);
  o->allocstall = m2(a->allocstall, b->allocstall);
  o->swapPages = m2(a->swapPages, b->swapPages);
  o->refaults = m2(a->refaults, b->refaults);
  o->directScan = m2(a->directScan, b->directScan);
  o->ioAwaitMs = m2(a->ioAwaitMs, b->ioAwaitMs);
  o->ioUtilPct = m2(a->ioUtilPct, b->ioUtilPct);
  o->ioReadShare = m2(a->ioReadShare, b->ioReadShare);
  o->ioIops = m2(a->ioIops, b->ioIops);
  o->gpuUtil = m2(a->gpuUtil, b->gpuUtil);
  o->gpuFreqPct = m2(a->gpuFreqPct, b->gpuFreqPct);
  o->tCpu = maxNan(a->tCpu, b->tCpu);
  o->tGpu = maxNan(a->tGpu, b->tGpu);
  o->tBat = maxNan(a->tBat, b->tBat);
  o->bgCpuPct = m2(a->bgCpuPct, b->bgCpuPct);
  o->irqPerSec = m2(a->irqPerSec, b->irqPerSec);
  o->irqSkew = m2(a->irqSkew, b->irqSkew);
  o->thermalClamp = a->thermalClamp > b->thermalClamp ? a->thermalClamp : b->thermalClamp;
  o->fr.fps = (a->fr.fps + b->fr.fps) / 2;
  o->fr.avgMs = (a->fr.avgMs + b->fr.avgMs) / 2;
  o->fr.p50 = (a->fr.p50 + b->fr.p50) / 2;
  o->fr.p90 = (a->fr.p90 + b->fr.p90) / 2;
  o->fr.p95 = (a->fr.p95 + b->fr.p95) / 2;
  o->fr.p99 = (a->fr.p99 + b->fr.p99) / 2;
  o->fr.maxMs = a->fr.maxMs > b->fr.maxMs ? a->fr.maxMs : b->fr.maxMs;
  o->fr.jankPct = (a->fr.jankPct + b->fr.jankPct) / 2;
  o->fr.bigJankPct = (a->fr.bigJankPct + b->fr.bigJankPct) / 2;
  o->fr.freezes = a->fr.freezes > b->fr.freezes ? a->fr.freezes : b->fr.freezes;
  o->fr.count = (a->fr.count + b->fr.count) / 2;
  o->fr.ok = a->fr.ok && b->fr.ok;
}

static int ge(double v, double lim) { return !isnan(v) && v >= lim; }
static int le(double v, double lim) { return !isnan(v) && v <= lim; }

void anaClassify(const Ctx *c, const WinStats *w, Findings *f) {
  const Thresholds *th = &c->plan.th;
  memset(f, 0, sizeof *f);
  for (int i = 0; i < c->topo.nPol && i < w->nClu; i++)
    if (ge(w->cluMaxCore[i], th->dvfsUtilPct) && le(w->cluFreqPct[i], th->dvfsFreqPct)) {
      f->cluMask |= 1u << i;
      f->on[fnDvfsLag] = 1;
      f->score[fnDvfsLag] += w->cluMaxCore[i];
    }
  if (c->topo.nPol >= 2)
    for (int k = 0; k < w->hotN; k++)
      if (w->hot[k].cpuPct >= th->placementHotPct && !isnan(w->hot[k].bigShare) &&
          w->hot[k].bigShare < th->placementBigShare) {
        f->on[fnPlacement] = 1;
        f->score[fnPlacement] += w->hot[k].cpuPct;
      }
  if (w->hotN > 0 && w->hot[0].cpuPct >= th->placementHotPct && ge(w->hot[0].waitUs, th->schedWaitUs)) {
    f->on[fnSchedLatency] = 1;
    f->score[fnSchedLatency] = w->hot[0].waitUs;
  }
  if (ge(w->gpuUtil, th->gpuBusyPct)) {
    f->on[fnGpuBound] = 1;
    f->score[fnGpuBound] = w->gpuUtil;
    if (le(w->gpuFreqPct, th->gpuLagFreqPct)) f->on[fnGpuFreqLag] = 1;
    if (ge(w->gpuFreqPct, th->gpuSatFreqPct)) f->on[fnGpuSaturated] = 1;
  }
  if (ge(w->allocstall, th->allocstallPerSec) || ge(w->memPsiFull, th->memFullPct) ||
      (ge(w->memPsiSome, th->memPsiPct) && ge(w->directScan, 1.0))) {
    f->on[fnMemReclaim] = 1;
    f->score[fnMemReclaim] = w->allocstall;
  }
  if (ge(w->swapPages, th->swapPagesPerSec)) {
    f->on[fnMemSwap] = 1;
    f->score[fnMemSwap] = w->swapPages;
  }
  if (ge(w->ioPsiSome, th->ioPsiPct) || ge(w->ioAwaitMs, th->ioAwaitMs)) {
    if (isnan(w->ioReadShare) || w->ioReadShare >= 0.5) f->on[fnIoLatency] = 1;
    else f->on[fnIoInterference] = 1;
    f->score[fnIoLatency] = f->score[fnIoInterference] = w->ioAwaitMs;
  }
  if (w->thermalClamp > 0 || ge(w->tCpu, c->plan.limCpuC - c->plan.softMarginC) ||
      ge(w->tGpu, c->plan.limGpuC - c->plan.softMarginC) || ge(w->tBat, c->plan.limBatC - c->plan.softMarginC))
    f->on[fnThermal] = 1;
  if (ge(w->irqSkew, th->irqSkew) && ge(w->irqPerSec, 2000.0)) f->on[fnIrq] = 1;
}

static void addCand(const Ctx *c, int *cand, int *n, int max, int g) {
  if (*n >= max || !c->plan.enabled[g] || !c->supported[g]) return;
  for (int i = 0; i < *n; i++)
    if (cand[i] == g) return;
  cand[(*n)++] = g;
}

int anaCandidates(const Ctx *c, const Findings *f, int *cand, int max) {
  int n = 0;
  if (f->on[fnThermal]) return 0;
  if (f->on[fnDvfsLag]) { addCand(c, cand, &n, max, gCpuFloor); addCand(c, cand, &n, max, gCpuRate); }
  if (f->on[fnPlacement] || f->on[fnSchedLatency]) addCand(c, cand, &n, max, gTopUclamp);
  if (f->on[fnGpuFreqLag]) addCand(c, cand, &n, max, gGpuFloor);
  if (f->on[fnMemReclaim]) addCand(c, cand, &n, max, gMemReclaim);
  if (f->on[fnMemSwap]) addCand(c, cand, &n, max, gMemSwap);
  if (f->on[fnIoLatency]) addCand(c, cand, &n, max, gIoReadAhead);
  if (f->on[fnIoInterference]) addCand(c, cand, &n, max, gIoSched);
  if (n > c->plan.maxTrials) n = c->plan.maxTrials;
  return n;
}

int anaTargetMet(const Ctx *c, const WinStats *w) {
  const Thresholds *th = &c->plan.th;
  return w->fr.ok && w->fr.fps >= th->targetFps * 0.92 && w->fr.jankPct <= th->targetJankPct &&
         w->fr.bigJankPct <= 0.5 && w->fr.freezes == 0;
}

static double maxd(double a, double b) { return a > b ? a : b; }

Verdict anaVerdict(const Ctx *c, const WinStats *ref, const WinStats *aft, double nP95, double nFps,
                   double nJank, Delta *d) {
  double mP95 = maxd(0.08, 2 * nP95), mFps = maxd(0.05, 2 * nFps), mJank = maxd(3.0, 2 * nJank);
  memset(d, 0, sizeof *d);
  if (!aft->fr.ok || !ref->fr.ok || aft->fr.count < c->plan.minFrames || ref->fr.p95 <= 0 || ref->fr.fps <= 0)
    return vdInconclusive;
  d->p95Pct = (aft->fr.p95 - ref->fr.p95) / ref->fr.p95;
  d->fpsPct = (aft->fr.fps - ref->fr.fps) / ref->fr.fps;
  d->jankPts = aft->fr.jankPct - ref->fr.jankPct;
  d->stability = (!isnan(aft->memPsiFull) && !isnan(ref->memPsiFull) && aft->memPsiFull - ref->memPsiFull >= 1.0) ||
                 (!isnan(aft->cpuPsi) && !isnan(ref->cpuPsi) && aft->cpuPsi - ref->cpuPsi >= 5.0) ||
                 aft->fr.freezes > ref->fr.freezes + 1 ||
                 ge(aft->tCpu, c->plan.limCpuC - c->plan.softMarginC) ||
                 ge(aft->tGpu, c->plan.limGpuC - c->plan.softMarginC) ||
                 ge(aft->tBat, c->plan.limBatC - c->plan.softMarginC);
  if (d->p95Pct > mP95 || d->fpsPct < -mFps || d->jankPts > mJank || d->stability) return vdRegressed;
  if (d->p95Pct < -mP95 || d->jankPts < -mJank || d->fpsPct > mFps) return vdImproved;
  return vdNeutral;
}
