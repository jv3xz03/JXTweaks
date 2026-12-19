/*
session.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int backoffOrder[] = { gTopUclamp, gCpuRate, gMemReclaim, gMemSwap, gIoReadAhead, gIoSched };

enum { cutoffC = 47, checkMs = 2000, cooldownMs = 60000, retryMs = 30000, reliefMs = 300000, lowReliefMs = 120000, pressureReliefMs = 60000, exitMisses = 8, idleHotPct = 40 };

static int thermalCutoffC(const Ctx *c) {
  int base = 55;
  if (c->dev.soc == socMediatek || c->dev.soc == socUnisoc) base = 52;
  else if (c->dev.soc == socQualcomm) base = 55;
  else if (c->dev.soc == socExynos || c->dev.soc == socTensor) base = 53;
  else if (c->dev.soc == socKirin) base = 50;
  MemInfo m;
  if (memInfoRead(&m) && m.totalKb <= 4608LL * 1024) base -= 2;
  return base;
}

static const int pinGroups[] = { gSoc, gGpuFloor, gCpuFloor };

void sesInit(Ctx *c) { memset(&c->ses, 0, sizeof c->ses); }

static void resetTuning(Session *s) {
  s->nBase = s->nCand = s->ci = s->trialStep = s->nRes = s->nKept = s->winOpen = 0;
  memset(&s->fnd, 0, sizeof s->fnd);
}

static void finish(Ctx *c, VerState v, const char *why) {
  Session *s = &c->ses;
  s->ph = phSteady;
  s->ver = v;
  s->winOpen = 0;
  frameSessionEnd();
  if (why && why[0]) logSuccess("%s: %s", s->pkg, why);
}

static void lock(Ctx *c, const char *why) {
  Session *s = &c->ses;
  s->lockout = 1;
  snprintf(s->lockWhy, sizeof s->lockWhy, "%s", why);
  s->ph = phSteady;
  s->ver = vsLocked;
  s->winOpen = 0;
  s->lockAt = nowMs();
  frameSessionEnd();
}

static int applyEach(Ctx *c, int group, const Wr *w, int n, int *failed) {
  char err[256];
  int done = 0;
  for (int i = 0; i < n; i++) {
    int r = engApplyGroup(&c->eng, group, &w[i], 1, err, sizeof err);
    if (r >= 0) {
      done += r;
      continue;
    }
    logError("apply %s failed: %s", groupNames[group], err);
    if (failed) ++*failed;
  }
  return done;
}

static void thermalOn(Ctx *c) {
  static Wr w[maxWrites];
  Session *s = &c->ses;
  double tb = thermBat(&c->therm);
  int found, n, failed = 0;
  int dynCutoff = thermalCutoffC(c);
  if (s->cutoff || s->lockout || engGroupActive(&c->eng, gThermal)) return;
  if (isnan(tb) || tb >= dynCutoff) {
    s->cutoff = 1;
    logError(isnan(tb) ? "Cutoff: battery temperature unreadable, thermal limits left stock"
                       : "Cutoff: battery too hot, thermal limits left stock");
    return;
  }
  found = socThermal(c, w, maxWrites);
  n = applyEach(c, gThermal, w, found, &failed);
  if (n) {
    logSuccess("thermal limits raised for %s (%d controls)", s->pkg, n);
    for (int i = 0; i < c->eng.n; i++)
      if (c->eng.e[i].active && c->eng.e[i].group == gThermal)
        logSuccess("thermal control: %s = %s", c->eng.e[i].path, c->eng.e[i].applied);
  } else if (failed) logError("Thermal Limits: %d controls rejected the write, stock thermal kept", failed);
  else if (found) logSuccess("Thermal Limits: %d controls already at target, nothing changed", found);
  else logError("Thermal Limits: no supported control, stock thermal kept");
}

static void cutoffCheck(Ctx *c) {
  Session *s = &c->ses;
  double tb;
  int dynCutoff = thermalCutoffC(c);
  if (!s->cfg.thermal || s->cutoff) return;
  tb = thermBat(&c->therm);
  if (!isnan(tb) && tb < dynCutoff) return;
  engRevertGroup(&c->eng, gThermal);
  s->cutoff = 1;
  logSuccess("Cutoff: battery %.1f C, stock thermal limits restored", tb);
}

static void thermalHold(Ctx *c) {
  static Wr w[maxPolicies];
  int n, done = 0;
  if (c->dev.soc != socMediatek || !engGroupActive(&c->eng, gThermal)) return;
  n = socPpm(w, maxPolicies);
  for (int i = 0; i < n; i++)
    for (int k = 0; k < c->eng.n; k++) {
      const Entry *e = &c->eng.e[k];
      if (!e->active || strcmp(e->path, w[i].path) || strcmp(e->applied, w[i].val)) continue;
      done += !fsWrite(w[i].path, w[i].val);
      break;
    }
  if (done) logSuccess("thermal: system re-enabled %d throttle policies, disabled again", done);
}

static void sesStart(Ctx *c, const FgApp *app, int64_t now) {
  Session *s = &c->ses;
  Game *g = gamesFind(&c->games, app->pkg);
  memset(s, 0, sizeof *s);
  s->active = 1;
  s->pid = app->pid;
  s->cfg = *g;
  s->phStart = now;
  snprintf(s->pkg, sizeof s->pkg, "%s", app->pkg);
  snprintf(c->eng.game, sizeof c->eng.game, "%s", app->pkg);
  frameSessionReset();
  timelineStart(s->pkg, nowMs());
  framePaceInit(app->pkg);
  framePaceSetTargetFps(c->plan.th.targetFps);
  logSuccess("game detected: %s (pid %d, profile %s)", app->pkg, app->pid, g->profile);
  if (g->dnd) dndApply(&c->eng);
  if (g->thermal) thermalOn(c);
  if (!g->tweaks) { s->ph = phSteady; s->ver = vsNone; return; }
  if (!c->plan.loaded) {
    logError("no active profile from JXProfiler: tweaks disabled");
    s->ph = phSteady;
    s->ver = vsUnavailable;
    return;
  }
  s->ph = phWarmup;
  s->ver = vsPending;
}

static void sampleGameMemory(Session *s) {
  char path[48], buf[4096];
  const char *p;
  snprintf(path, sizeof path, "/proc/%d/status", s->pid);
  if (fsRead(path, buf, sizeof buf) <= 0) return;
  if ((p = strstr(buf, "VmRSS:"))) s->gameRssKb = strtoll(p + 6, NULL, 10);
  if ((p = strstr(buf, "VmSwap:"))) s->gameSwapKb = strtoll(p + 7, NULL, 10);
}

static void forgetSession(Session *s) {
  WinStats ref = s->ref, last = s->last;
  Findings fnd = s->fnd;
  TrialRes res[maxCand];
  int nRes = s->nRes;
  long long rss = s->gameRssKb, swap = s->gameSwapKb;
  memcpy(res, s->res, sizeof res);
  memset(s, 0, sizeof *s);
  s->ref = ref;
  s->last = last;
  s->fnd = fnd;
  s->nRes = nRes;
  memcpy(s->res, res, sizeof res);
  s->gameRssKb = rss;
  s->gameSwapKb = swap;
}

void sesStop(Ctx *c, const char *why) {
  Session *s = &c->ses;
  int left, blind;
  if (!s->active) return;
  blind = engBlindCount(&c->eng);
  left = engRevertAll(&c->eng);
  frameSessionEnd();
  framePaceEnd();
  if (left) logError("restore incomplete after %s: %d entries remain, retrying while idle", s->pkg, left);
  else if (blind) logSuccess("game exit (%s): readable controls restored, %d write-only controls released without readback", why, blind);
  else logSuccess("game exit (%s): all changes restored", why);
  if (s->overrides) logSuccess("system changed tweaked values during the game: %d rewrites", s->overrides);
  s->overrides = 0;
  appsRelease();
  appsUnboost();
  c->eng.game[0] = 0;
  forgetSession(s);
}

void sesSync(Ctx *c, int64_t now) {
  Session *s = &c->ses;
  Game *g;
  int reverted = 0;
  if (!s->active) return;
  g = gamesFind(&c->games, s->pkg);
  if (!g || (!g->tweaks && !g->dnd && !g->thermal)) { sesStop(c, "game removed from list"); return; }
  if (g->dnd && !c->eng.dnd && !s->cfg.dnd) dndApply(&c->eng);
  if (!g->dnd && c->eng.dnd) dndRestore(&c->eng);
  if (!g->tweaks && s->cfg.tweaks) {
    engRevertAll(&c->eng);
    reverted = 1;
    if (g->dnd) dndApply(&c->eng);
    resetTuning(s);
    s->ph = phSteady;
    s->ver = vsNone;
    logSuccess("tweaks disabled for %s: restored", s->pkg);
  } else if (g->tweaks && !s->cfg.tweaks && c->plan.loaded) {
    resetTuning(s);
    s->ph = phWarmup;
    s->ver = vsPending;
    s->phStart = now;
  } else if (g->tweaks && strcmp(g->profile, s->cfg.profile) && s->ph != phWarmup) {
    engRevertAll(&c->eng);
    reverted = 1;
    if (g->dnd) dndApply(&c->eng);
    resetTuning(s);
    s->ph = phWarmup;
    s->ver = vsPending;
    s->phStart = now;
  }
  if (g->thermal && (!s->cfg.thermal || reverted)) thermalOn(c);
  else if (!g->thermal && engGroupActive(&c->eng, gThermal)) {
    engRevertGroup(&c->eng, gThermal);
    logSuccess("stock thermal throttling restored");
  }
  s->cfg = *g;
}

static int pinned(const Ctx *c) {
  for (size_t i = 0; i < sizeof pinGroups / sizeof *pinGroups; i++)
    if (engGroupActive(&c->eng, pinGroups[i])) return 1;
  return 0;
}

static void releasePins(Ctx *c) {
  for (size_t i = 0; i < sizeof pinGroups / sizeof *pinGroups; i++)
    if (engGroupActive(&c->eng, pinGroups[i])) {
      engRevertGroup(&c->eng, pinGroups[i]);
      logSuccess("thermal: released %s", groupNames[pinGroups[i]]);
    }
}

static void guard(Ctx *c) {
  Session *s = &c->ses;
  double tc = thermCpu(&c->therm), tg = thermGpu(&c->therm), tb = thermBat(&c->therm);
  if (s->cfg.thermal && !s->cutoff) return;
  int dynCpuLim = c->plan.limCpuC;
  int dynGpuLim = c->plan.limGpuC;
  if (c->dev.soc == socMediatek || c->dev.soc == socUnisoc) {
    dynCpuLim += 2;
    dynGpuLim += 2;
  }
  MemInfo m;
  if (memInfoRead(&m) && m.totalKb <= 4608LL * 1024) {
    dynCpuLim += 2;
    dynGpuLim += 2;
  }
  int hard = (!isnan(tc) && tc >= dynCpuLim) || (!isnan(tg) && tg >= dynGpuLim) ||
             (!isnan(tb) && tb >= c->plan.limBatC);
  int soft = (!s->lockout || pinned(c)) &&
             ((!isnan(tc) && tc >= dynCpuLim - c->plan.softMarginC) ||
              (!isnan(tg) && tg >= dynGpuLim - c->plan.softMarginC) ||
              (!isnan(tb) && tb >= c->plan.limBatC - c->plan.softMarginC));
  if (!engActiveCount(&c->eng) && s->ph != phTrial && s->ph != phBaseline) return;
  if (hard) {
    engRevertAll(&c->eng);
    if (s->cfg.dnd) dndApply(&c->eng);
    lock(c, "thermal limit");
    logError("thermal limit reached (cpu %.1f gpu %.1f battery %.1f C): tweaks restored for this session", tc, tg, tb);
    return;
  }
  if (soft && engActiveCount(&c->eng)) {
    int wasPinned = pinned(c);
    releasePins(c);
    for (size_t i = 0; !wasPinned && i < sizeof backoffOrder / sizeof *backoffOrder; i++)
      if (engGroupActive(&c->eng, backoffOrder[i])) {
        engRevertGroup(&c->eng, backoffOrder[i]);
        logSuccess("thermal soft limit: backed off %s", groupNames[backoffOrder[i]]);
        break;
      }
    lock(c, "thermal soft limit");
    return;
  }
}

static int applyDirect(Ctx *c) {
  static Wr w[maxWrites];
  static const int groups[] = { gSoc, gCpuFloor, gCpuRate, gTopUclamp, gGpuFloor, gMemReclaim, gMemSwap, gIoReadAhead, gIoSched };
  const char *name = c->ses.cfg.profile;
  const Profile *pr = planProfile(&c->plan, name);
  int level = !strcmp(name, "performance") ? 2 : !c->plan.adaptive;
  char why[96];
  int applied = 0;
  for (size_t i = 0; i < sizeof groups / sizeof *groups; i++) {
    int g = groups[i], n;
    if (!c->plan.enabled[g] || !c->supported[g]) continue;
    if (g == gCpuRate && !strcmp(name, "performance")) continue;
    why[0] = 0;
    n = g == gSoc ? (level ? socPlan(c, level, w, maxWrites) : 0)
                  : twPlan(c, g, pr, ~0u, w, maxWrites, why, sizeof why);
    if (why[0]) logSuccess("%s skipped: %s", groupNames[g], why);
    n = applyEach(c, g, w, n, NULL);
    if (n) logSuccess("%s applied (%d writes)", groupNames[g], n);
    applied += n;
  }
  if (engBlindCount(&c->eng)) logSuccess("%d writes have no readback: accepted, not verified", engBlindCount(&c->eng));
  for (int i = 0; i < c->eng.n; i++)
    if (c->eng.e[i].active && c->eng.e[i].blind) logSuccess("no readback: %s = %s", c->eng.e[i].path, c->eng.e[i].applied);
  return applied;
}

static void directApply(Ctx *c, int64_t now) {
  Session *s = &c->ses;
  appsClean(c);
  s->cleanAt = now;
  if (!applyDirect(c)) {
    finish(c, vsUnavailable, "nothing could be applied");
    return;
  }
  appsBoost(c, s->pid);
  s->ver = !strcmp(s->cfg.profile, "performance") ? vsMax : vsApplied;
  s->sampled = 0;
  s->checkWin = now;
  s->ph = phSteady;
}

static const char *shown(char *out, size_t n, double v) {
  if (isnan(v)) return "n/a";
  snprintf(out, n, "%.1f", v);
  return out;
}

static void logWindow(const Session *s) {
  const WinStats *w = &s->last;
  char cpu[12], gpu[12], bat[12], load[12], mem[12], found[96] = "";
  size_t len = 0;
  for (int f = 0; f < fnCount && len < sizeof found; f++)
    if (s->fnd.on[f]) len += (size_t)snprintf(found + len, sizeof found - len, " %s", findingNames[f]);
  logSuccess("frames %.1f fps p50 %.1f p95 %.1f p99 %.1f period %.1f ms jank %.1f%% freezes %d | temp cpu %s gpu %s bat %s | gpuLoad %s memStall %s |%s",
             w->fr.fps, w->fr.p50, w->fr.p95, w->fr.p99, w->fr.periodMs, w->fr.jankPct, w->fr.freezes, shown(cpu, sizeof cpu, w->tCpu),
             shown(gpu, sizeof gpu, w->tGpu), shown(bat, sizeof bat, w->tBat), shown(load, sizeof load, w->gpuUtil),
             shown(mem, sizeof mem, w->memPsiSome), found[0] ? found : " no bottleneck");
}

static void logContext(Ctx *c) {
  const WinStats *w = &c->ses.last;
  char on[64], bg[160] = "";
  size_t len = 0;
  long long hz = gpuCurHz(&c->gpu);
  if (fsRead("/sys/devices/system/cpu/online", on, sizeof on) <= 0) snprintf(on, sizeof on, "n/a");
  for (int i = 0; i < w->bgN && len < sizeof bg; i++)
    len += (size_t)snprintf(bg + len, sizeof bg - len, " %s %.0f%%", w->bg[i].comm, w->bg[i].cpuPct);
  logSuccess("context: cores online %s | top background%s | gpu load from %s%s, clock %lld MHz from %s", on, bg,
             c->gpu.utilPath[0] ? c->gpu.utilPath : "none", c->gpu.live ? "" : " (never above 0)",
             hz > 0 ? hz / 1000000 : -1LL, c->gpu.freqPath[0] ? c->gpu.freqPath : "none");
}

static void measure(Ctx *c, int64_t now) {
  Session *s = &c->ses;
  if (!s->winOpen) {
    anaWindowBegin(c, &s->a, &s->acc);
    s->winOpen = 1;
    s->winStart = now;
    return;
  }
  anaWindowTick(c, &s->acc, s->pkg, s->pid);
  if (now - s->winStart < (int64_t)c->plan.windowSec * 1000) return;
  anaWindowEnd(c, &s->a, &s->b, &s->acc, s->pid, &s->last);
  s->winOpen = 0;
  anaClassify(c, &s->last, &s->fnd);
  int idle = s->last.hotN && s->last.hot[0].cpuPct < idleHotPct;
  if (s->last.fr.ok) {
    if (!idle && !s->ref.fr.ok) s->ref = s->last;
    logWindow(s);
    logContext(c);
  }
  s->checkWin = now;
  if (!s->last.fr.ok && ++s->measures < 2) return;
  s->sampled = !idle;
  finish(c, s->ver, !s->last.fr.ok ? "frame data unavailable" : idle ? "light load sample, measuring again later" : NULL);
}

static void baseline(Ctx *c, int64_t now) {
  Session *s = &c->ses;
  int64_t winMs = (int64_t)c->plan.windowSec * 1000;
  if (!s->winOpen) {
    if (!s->baseStart) s->baseStart = now;
    anaWindowBegin(c, &s->a, &s->acc);
    s->winOpen = 1;
    s->winStart = now;
    return;
  }
  anaWindowTick(c, &s->acc, s->pkg, s->pid);
  if (now - s->winStart < winMs) return;
  anaWindowEnd(c, &s->a, &s->b, &s->acc, s->pid, &s->last);
  s->winOpen = 0;
  if (s->last.fr.ok && s->last.fr.count >= c->plan.minFrames) s->base[s->nBase++] = s->last;
  if (s->nBase < 2) {
    if (now - s->baseStart > (int64_t)c->plan.maxBaselineSec * 1000) {
      if (c->plan.unverified) {
        applyDirect(c);
        finish(c, vsUnverified, "frame data unavailable, applied profile defaults without frame verification");
      } else {
        logError("frame data unavailable for %s: tweaks not applied (cannot verify)", s->pkg);
        finish(c, vsUnavailable, NULL);
      }
    }
    return;
  }
  anaMean(&s->base[0], &s->base[1], &s->ref);
  s->noiseP95 = fabs(s->base[0].fr.p95 - s->base[1].fr.p95) / (s->ref.fr.p95 > 0 ? s->ref.fr.p95 : 1);
  s->noiseFps = fabs(s->base[0].fr.fps - s->base[1].fr.fps) / (s->ref.fr.fps > 0 ? s->ref.fr.fps : 1);
  s->noiseJank = fabs(s->base[0].fr.jankPct - s->base[1].fr.jankPct);
  anaClassify(c, &s->ref, &s->fnd);
  if (anaTargetMet(c, &s->ref)) {
    finish(c, vsNotNeeded, "target met (no tweaks needed)");
    return;
  }
  s->nCand = anaCandidates(c, &s->fnd, s->cand, maxCand);
  if (!s->nCand) {
    if (s->fnd.on[fnThermal]) finish(c, vsNotNeeded, "thermally limited: no tweaks applied (hardware protection respected)");
    else finish(c, vsNotNeeded, "no tunable bottleneck found: no tweaks applied");
    return;
  }
  s->ph = phTrial;
  s->ci = 0;
  s->trialStep = 0;
}

static void recordTrial(Session *s, int g, Verdict v, const WinStats *ref, const WinStats *aft, const char *note) {
  TrialRes *r;
  if (s->nRes >= maxCand) return;
  r = &s->res[s->nRes++];
  r->group = g;
  r->v = v;
  r->p95a = ref->fr.p95;
  r->p95b = aft->fr.p95;
  r->fpsa = ref->fr.fps;
  r->fpsb = aft->fr.fps;
  r->janka = ref->fr.jankPct;
  r->jankb = aft->fr.jankPct;
  snprintf(r->note, sizeof r->note, "%s", note);
}

static void trial(Ctx *c, int64_t now) {
  Session *s = &c->ses;
  static Wr w[maxWrites];
  int g;
  if (s->lockout) return;
  if (s->ci >= s->nCand) {
    finish(c, s->nKept ? vsVerified : vsNoGain, NULL);
    logSuccess("%s tuning finished: %d kept, %d reverted", s->pkg, s->nKept, s->nRes - s->nKept);
    return;
  }
  g = s->cand[s->ci];
  if (s->trialStep == 0) {
    char why[96], err[160];
    int n = twPlan(c, g, planProfile(&c->plan, s->cfg.profile), s->fnd.cluMask ? s->fnd.cluMask : ~0u, w,
                   maxWrites, why, sizeof why);
    if (n <= 0) {
      logSuccess("skipped %s: %s", groupNames[g], why[0] ? why : "nothing to change");
      s->ci++;
      return;
    }
    err[0] = 0;
    n = engApplyGroup(&c->eng, g, w, n, err, sizeof err);
    if (n <= 0) {
      if (n < 0) logError("apply %s failed: %s", groupNames[g], err);
      else logSuccess("skipped %s: values already at target", groupNames[g]);
      s->ci++;
      return;
    }
    s->stepStart = now;
    s->trialStep = 1;
    return;
  }
  if (s->trialStep == 1) {
    if (now - s->stepStart < (int64_t)c->plan.settleSec * 1000) return;
    anaWindowBegin(c, &s->a, &s->acc);
    s->winOpen = 1;
    s->winStart = now;
    s->trialStep = 2;
    return;
  }
  anaWindowTick(c, &s->acc, s->pkg, s->pid);
  if (now - s->winStart < (int64_t)c->plan.windowSec * 1000) return;
  {
    WinStats aft;
    Delta d;
    Verdict v;
    char note[80];
    anaWindowEnd(c, &s->a, &s->b, &s->acc, s->pid, &aft);
    s->winOpen = 0;
    s->last = aft;
    v = anaVerdict(c, &s->ref, &aft, s->noiseP95, s->noiseFps, s->noiseJank, &d);
    snprintf(note, sizeof note, "p95 %+.1f%% fps %+.1f%% jank %+.1fpt", d.p95Pct * 100, d.fpsPct * 100, d.jankPts);
    recordTrial(s, g, v, &s->ref, &aft, note);
    if (v == vdImproved) {
      s->nKept++;
      s->ref = aft;
      logSuccess("kept %s: %s", groupNames[g], note);
    } else {
      engRevertGroup(&c->eng, g);
      logSuccess("reverted %s (%s): %s", groupNames[g],
                 v == vdRegressed ? "regressed" : (v == vdNeutral ? "no measurable gain" : "inconclusive"), note);
    }
    s->ci++;
    s->trialStep = 0;
  }
}

static int cooled(const Ctx *c) {
  double margin = c->plan.softMarginC + 1;
  int dynCpuLim = c->plan.limCpuC;
  int dynGpuLim = c->plan.limGpuC;
  if (c->dev.soc == socMediatek || c->dev.soc == socUnisoc) {
    dynCpuLim += 2;
    dynGpuLim += 2;
  }
  MemInfo mi;
  if (memInfoRead(&mi) && mi.totalKb <= 4608LL * 1024) {
    dynCpuLim += 2;
    dynGpuLim += 2;
  }
  return !(thermCpu(&c->therm) >= dynCpuLim - margin) && !(thermGpu(&c->therm) >= dynGpuLim - margin) &&
         thermBat(&c->therm) < c->plan.limBatC - margin;
}

static void resume(Ctx *c, int64_t now) {
  Session *s = &c->ses;
  engRevertAll(&c->eng);
  if (s->cfg.dnd) dndApply(&c->eng);
  resetTuning(s);
  s->lockout = 0;
  s->lockWhy[0] = 0;
  s->ph = phWarmup;
  s->ver = vsPending;
  s->phStart = now;
  if (s->cfg.thermal) thermalOn(c);
  logSuccess("thermal: cooled down, applying again");
}

static void step(Ctx *c, int64_t now) {
  Session *s = &c->ses;
  cutoffCheck(c);
  guard(c);
  if (s->lockout && s->cfg.tweaks && c->plan.loaded && now - s->lockAt >= cooldownMs && cooled(c)) resume(c, now);
  if (now - s->checkAt >= checkMs) {
    s->checkAt = now;
    s->overrides += engReassert(&c->eng);
    if (!s->miss) {
      thermalHold(c);
      sampleGameMemory(s);
    }
    if (!s->miss) {
      if (engGroupActive(&c->eng, gSoc)) appsKeep(c);
      {
        int mp = memLevel(), iop = ioPressure();
        int wait = (mp >= 2 || iop >= 2) ? pressureReliefMs : (memLowRam() ? lowReliefMs : reliefMs);
        if (c->hasPsi && (mp >= 2 || iop >= 2)) wait = pressureReliefMs;
        if (now - s->cleanAt >= wait) {
          int inTuning = (s->ph == phBaseline || s->ph == phTrial || s->ph == phMeasure);
          int inGameplay = s->ph == phSteady;
          int heavyLoad = (!isnan(s->last.gpuUtil) && s->last.gpuUtil > 70) || (!isnan(s->last.cluUtil[0]) && s->last.cluUtil[0] > 70);
          MemInfo mi;
          int criticalMem = 0;
          if (memInfoRead(&mi) && mi.totalKb > 0) {
            criticalMem = (mi.availKb * 100 / mi.totalKb) < 5;
          }
          int criticalPsi = (!isnan(s->last.memPsiFull) && s->last.memPsiFull > 10.0);
          if (!inTuning && !inGameplay && !heavyLoad && !criticalMem && !criticalPsi) {
            if (mp >= 1 && appsRelieve(c)) s->cleanAt = now;
            else if (iop >= 2 && appsRelieveIo(c)) s->cleanAt = now;
          }
        }
      }
    }
  }
  if (s->miss) {
    s->winOpen = 0;
    if (s->trialStep == 2) s->trialStep = 1;
    return;
  }
  if (c->plan.timeline) timelineTick(s->pkg, thermCpu(&c->therm), now);
  if (!s->cfg.tweaks) return;
  if (s->ph == phSteady && !s->lockout && c->plan.loaded && (!c->plan.adaptive || strcmp(s->cfg.profile, "balanced"))) {
    int wait = s->sampled ? c->plan.remeasureSec : c->plan.firstSampleSec;
    if (wait > 0 && now - s->checkWin >= (int64_t)wait * 1000 && memLevel() < 2) {
      s->ph = phMeasure;
      s->measures = 0;
    }
  }
  if (s->ph == phSteady && framePaceActive()) {
    framePaceTick(now);
  }
  switch (s->ph) {
    case phWarmup:
      if (!c->plan.adaptive || strcmp(s->cfg.profile, "balanced")) directApply(c, now);
      else if (now - s->phStart >= (int64_t)c->plan.warmupSec * 1000) {
        s->ph = phBaseline;
        s->baseStart = 0;
      }
      break;
    case phMeasure: measure(c, now); break;
    case phBaseline: baseline(c, now); break;
    case phTrial: trial(c, now); break;
    default: break;
  }
}

int sesTick(Ctx *c, int64_t now) {
  Session *s = &c->ses;
  Fg fg;
  int gi;
  if (s->active) {
    Game *g = gamesFind(&c->games, s->pkg);
    if (!g || (!g->tweaks && !g->dnd && !g->thermal)) sesStop(c, "removed from game list");
  }
  if (!s->active && engActiveCount(&c->eng) && now - s->checkAt >= retryMs) {
    s->checkAt = now;
    if (!engRevertAll(&c->eng)) logSuccess("pending restore completed");
  }
  fgDetect(&fg);
  snprintf(c->fgSource, sizeof c->fgSource, "%s", fg.source);
  s->fgPkg[0] = 0;
  for (int i = 0; i < fg.n; i++)
    if (fg.app[i].adj <= 0) { snprintf(s->fgPkg, sizeof s->fgPkg, "%s", fg.app[i].pkg); break; }
  gi = fgPickGame(&fg, &c->games);
  dsTick(c, &fg, now);
  rfTick(c, &fg, now);
  if (!s->active) {
    if (gi >= 0) {
      if (++s->seen >= 2) sesStart(c, &fg.app[gi], now);
    } else s->seen = 0;
  } else {
    if (gi < 0 || strcmp(fg.app[gi].pkg, s->pkg)) {
      if (++s->miss >= exitMisses) sesStop(c, "left foreground");
    } else {
      s->miss = 0;
      s->pid = fg.app[gi].pid;
      sesSync(c, now);
    }
  }
  if (s->active) step(c, now);
  int baseInterval = s->active && (s->winOpen || s->ph == phTrial || s->ph == phBaseline || s->ph == phMeasure) ? c->plan.sampleMs : (s->active ? 1000 : c->plan.idleMs);
  return c->sampler.adaptive ? c->sampler.sampleMs : baseInterval;
}
