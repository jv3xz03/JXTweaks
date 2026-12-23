// session.rs
//
// By Jv3xz0

use crate::analysis::*;
use crate::config::Game;
use crate::cpu::cpuTopKhz;
use crate::device::SocVendor;
use crate::engine::Wr;
use crate::foreground::*;
use crate::frame::frameProbe;
use crate::soc::{socPlan, socPpm, socThermal};
use crate::sysmon::gpuCurHz;
use crate::tweaks::twPlan;
use crate::util::*;
use crate::Ctx;

const backoffOrder: [usize; 6] = [gTopUclamp, gCpuRate, gMemReclaim, gMemSwap, gIoReadAhead, gIoSched];
const pinGroups: [usize; 3] = [gSoc, gGpuFloor, gCpuFloor];
const checkMs: i64 = 2000;
const statusMs: i64 = 10000;
const cooldownMs: i64 = 60000;
const retryMs: i64 = 30000;
const idleHotPct: f64 = 40.0;

#[derive(Default, Clone, Copy, PartialEq)]
pub enum Phase {
  #[default]
  Idle,
  Warmup,
  Baseline,
  Trial,
  Steady,
  Measure,
}

#[derive(Default, Clone, Copy, PartialEq)]
pub enum VerState {
  #[default]
  None,
  Pending,
  Verified,
  NoGain,
  NotNeeded,
  Unavailable,
  Unverified,
  Locked,
  Max,
  Applied,
}

impl VerState {
  pub fn name(self) -> &'static str {
    ["none", "pending", "verified", "noGain", "notNeeded", "unavailable", "unverified", "locked", "maxLock", "applied"][self as usize]
  }
}

pub struct TrialRes {
  pub group: usize,
  pub v: Verdict,
  pub p95a: f64,
  pub p95b: f64,
  pub fpsa: f64,
  pub fpsb: f64,
  pub note: String,
}

#[derive(Default)]
pub struct Session {
  ph: Phase,
  pub ver: VerState,
  watch: ExitWatch,
  pub active: bool,
  pub pid: i64,
  seen: u32,
  winOpen: bool,
  nBase: usize,
  ci: usize,
  trialStep: u8,
  nKept: usize,
  pub lockout: bool,
  pub pkg: String,
  pub fgPkg: String,
  pub lockWhy: String,
  pub cfg: Game,
  phStart: i64,
  winStart: i64,
  baseStart: i64,
  stepStart: i64,
  base: [WinStats; 2],
  pub refStats: WinStats,
  pub last: WinStats,
  noiseP95: f64,
  noiseFps: f64,
  noiseJank: f64,
  pub fnd: Findings,
  cand: Vec<usize>,
  measures: u32,
  sampled: bool,
  cleaned: bool,
  gateNoted: bool,
  overrides: i64,
  checkAt: i64,
  checkWin: i64,
  lockAt: i64,
  lockRepAt: i64,
  statusAt: i64,
  pub gameRssKb: i64,
  pub gameSwapKb: i64,
  pub res: Vec<TrialRes>,
  a: Snap,
  acc: WinAcc,
}

impl Session {
  pub fn phaseName(&self) -> &'static str {
    if !self.active {
      return "idle";
    }
    match self.ph {
      Phase::Warmup => "warmup",
      Phase::Baseline => "baseline",
      Phase::Trial => "tuning",
      _ => "steady",
    }
  }

  pub fn addOverrides(&mut self, n: i64) {
    self.overrides += n;
  }

  fn resetTuning(&mut self) {
    self.nBase = 0;
    self.ci = 0;
    self.trialStep = 0;
    self.nKept = 0;
    self.winOpen = false;
    self.cand.clear();
    self.res.clear();
    self.fnd = Findings::default();
  }
}

fn finish(c: &mut Ctx, s: &mut Session, v: VerState, why: &str) {
  s.ph = Phase::Steady;
  s.ver = v;
  s.winOpen = false;
  c.frame.sessionEnd();
  if !why.is_empty() {
    logSuccess!("{}: {}", s.pkg, why);
  }
}

fn lock(c: &mut Ctx, s: &mut Session, why: &str) {
  s.lockout = true;
  s.lockWhy = why.to_string();
  s.ph = Phase::Steady;
  s.ver = VerState::Locked;
  s.winOpen = false;
  s.lockAt = nowMs();
  c.frame.sessionEnd();
}

fn applyEach(c: &mut Ctx, group: usize, w: &[Wr], failed: &mut usize) -> usize {
  let mut held = String::new();
  let mut done = 0;
  for x in w {
    if !held.is_empty() && x.path.starts_with(&held) && x.path.contains("/scaling_min_freq") {
      continue;
    }
    let err = match c.eng.applyGroup(group, std::slice::from_ref(x)) {
      Ok(r) => {
        done += r;
        continue;
      }
      Err(e) => e,
    };
    if err.contains("/cooling_device") {
      logSuccess!("cooling control left to the kernel: {}", err);
      continue;
    }
    if err.contains("/scaling_max_freq") || err.contains("/scaling_min_freq") {
      logSuccess!("CPU frequency limit is held by this device, left as is: {}", err);
      if let Some(at) = x.path.find("/scaling_max_freq") {
        held = x.path[..at].to_string();
      }
    } else if err.contains("write svc:") || err.contains("/bus_dcvs/") {
      logSuccess!("control locked by this device, left stock: {}", err);
    } else {
      logError!("apply {} failed: {}", groupNames[group], err);
    }
    *failed += 1;
  }
  done
}

fn thermalOn(c: &mut Ctx, s: &Session) {
  if c.eng.groupActive(gThermal) {
    return;
  }
  let w = socThermal(c);
  let mut failed = 0;
  let n = applyEach(c, gThermal, &w, &mut failed);
  if n > 0 {
    logSuccess!("thermal throttling disabled for {} ({} controls)", s.pkg, n);
    for x in c.eng.e.iter().filter(|x| x.active && x.group == gThermal) {
      logSuccess!("thermal control: {} = {}", x.path, x.applied);
    }
  } else if failed > 0 {
    logError!("Disable Thermal Throttling: {} controls rejected the write, stock thermal kept", failed);
  } else if !w.is_empty() {
    logSuccess!("Disable Thermal Throttling: {} controls already at target, nothing changed", w.len());
  } else {
    logError!("Disable Thermal Throttling: no supported control, stock thermal kept");
  }
}

fn thermalHold(c: &mut Ctx, s: &mut Session, now: i64) {
  if !c.eng.groupActive(gThermal) {
    return;
  }
  for e in c.eng.e.iter().filter(|e| e.active && e.group == gThermal && e.blind && !e.path.contains("/ppm/")) {
    let _ = fsWrite(&e.path, &e.applied);
  }
  if now - s.statusAt >= statusMs {
    s.statusAt = now;
    if c.eng.holdStatus() {
      logSuccess!("thermal: system reset the thermal status override, held again");
    }
  }
  if c.dev.soc != SocVendor::Mediatek {
    return;
  }
  let done = socPpm()
    .iter()
    .take(crate::cpu::maxPolicies)
    .filter(|w| c.eng.e.iter().any(|e| e.active && e.path == w.path && e.applied == w.val))
    .filter(|w| fsWrite(&w.path, &w.val).is_ok())
    .count();
  if done > 0 {
    logSuccess!("thermal: system re-enabled {} throttle policies, disabled again", done);
  }
}

fn revertTweaks(c: &mut Ctx, keepThermal: bool) {
  if !keepThermal {
    c.eng.revertAll();
    return;
  }
  for g in (0..gCount).filter(|&g| g != gThermal) {
    c.eng.revertGroup(g);
  }
  c.eng.dndRestore();
}

fn sesStart(c: &mut Ctx, s: &mut Session, app: &FgApp, now: i64) {
  let Some(g) = c.games.find(&app.pkg).cloned() else { return };
  *s = Session { active: true, pid: app.pid, cfg: g.clone(), phStart: now, pkg: app.pkg.clone(), ..Session::default() };
  c.eng.game = app.pkg.clone();
  c.frame.reset();
  if !c.hasSf {
    c.hasSf = frameProbe();
  }
  c.timeline.start(&s.pkg, nowMs());
  c.report.start(&s.pkg, nowMs());
  logSuccess!("game detected: {} (pid {}, profile {})", app.pkg, app.pid, g.profile);
  c.notify.post(if !g.tweaks || c.plan.loaded { "Tweaks applied" } else { "Tweaks unavailable, no profile" }, &app.pkg);
  if g.dnd {
    c.eng.dndApply();
  }
  if g.thermal {
    thermalOn(c, s);
  }
  if !g.tweaks {
    s.ph = Phase::Steady;
    s.ver = VerState::None;
  } else if !c.plan.loaded {
    logError!("no active profile from JXProfiler: tweaks disabled");
    s.ph = Phase::Steady;
    s.ver = VerState::Unavailable;
  } else {
    s.ph = Phase::Warmup;
    s.ver = VerState::Pending;
  }
  crate::report::write(c, s, "running");
}

fn sampleGameMemory(s: &mut Session) {
  let Some(buf) = fsRead(&format!("/proc/{}/status", s.pid), 4096) else { return };
  if let Some((_, v)) = buf.split_once("VmRSS:") {
    s.gameRssKb = atoi(v);
  }
  if let Some((_, v)) = buf.split_once("VmSwap:") {
    s.gameSwapKb = atoi(v);
  }
}

pub fn sesStop(c: &mut Ctx, s: &mut Session, why: &str) {
  if !s.active {
    return;
  }
  crate::report::write(c, s, &format!("ended ({})", why));
  let blind = c.eng.blindCount();
  let left = c.eng.revertAll();
  c.frame.sessionEnd();
  if left > 0 {
    logError!("restore incomplete after {}: {} entries remain, retrying while idle", s.pkg, left);
  } else if blind > 0 {
    logSuccess!("game exit ({}): readable controls restored, {} write-only controls released without readback", why, blind);
  } else {
    logSuccess!("game exit ({}): all changes restored", why);
  }
  c.notify.post(if left > 0 { "Restore incomplete" } else { "Tweaks restored" }, &s.pkg);
  if s.overrides > 0 {
    logSuccess!("system changed tweaked values during the game: {} rewrites", s.overrides);
  }
  c.apps.release();
  c.apps.unboost();
  c.eng.game.clear();
  // Keep the last results for the status page.
  let old = std::mem::take(s);
  s.refStats = old.refStats;
  s.last = old.last;
  s.fnd = old.fnd;
  s.res = old.res;
  s.gameRssKb = old.gameRssKb;
  s.gameSwapKb = old.gameSwapKb;
}

pub fn sesSync(c: &mut Ctx, s: &mut Session, now: i64) {
  if !s.active {
    return;
  }
  let Some(g) = c.games.find(&s.pkg).filter(|g| g.wanted()).cloned() else {
    sesStop(c, s, "game removed from list");
    return;
  };
  let mut reverted = false;
  if g.dnd && !c.eng.dnd && !s.cfg.dnd {
    c.eng.dndApply();
  }
  if !g.dnd && c.eng.dnd {
    c.eng.dndRestore();
  }
  let restart = |s: &mut Session| {
    s.resetTuning();
    s.ph = Phase::Warmup;
    s.ver = VerState::Pending;
    s.phStart = now;
  };
  if !g.tweaks && s.cfg.tweaks {
    revertTweaks(c, g.thermal);
    reverted = true;
    if g.dnd {
      c.eng.dndApply();
    }
    s.resetTuning();
    s.ph = Phase::Steady;
    s.ver = VerState::None;
    logSuccess!("tweaks disabled for {}: restored", s.pkg);
  } else if g.tweaks && !s.cfg.tweaks && c.plan.loaded {
    restart(s);
  } else if g.tweaks && g.profile != s.cfg.profile && s.ph != Phase::Warmup {
    revertTweaks(c, g.thermal);
    reverted = true;
    if g.dnd {
      c.eng.dndApply();
    }
    restart(s);
  }
  if g.thermal && (!s.cfg.thermal || reverted) {
    thermalOn(c, s);
  } else if !g.thermal && c.eng.groupActive(gThermal) {
    c.eng.revertGroup(gThermal);
    logSuccess!("stock thermal throttling restored");
  }
  s.cfg = g;
}

fn pinned(c: &Ctx) -> bool {
  pinGroups.iter().any(|&g| c.eng.groupActive(g))
}

fn releasePins(c: &mut Ctx) {
  for g in pinGroups {
    if c.eng.groupActive(g) {
      c.eng.revertGroup(g);
      logSuccess!("thermal: released {}", groupNames[g]);
    }
  }
}

fn guard(c: &mut Ctx, s: &mut Session) {
  if s.cfg.thermal {
    return;
  }
  let (tc, tg, tb) = (c.therm.cpuTemp(), c.therm.gpuTemp(), c.therm.batTemp());
  let p = &c.plan;
  let hard = tc >= p.limCpuC || tg >= p.limGpuC || tb >= p.limBatC;
  let near = tc >= p.limCpuC - p.softMarginC || tg >= p.limGpuC - p.softMarginC || tb >= p.limBatC - p.softMarginC;
  let soft = near && (!s.lockout || pinned(c));
  if c.eng.activeCount() == 0 && s.ph != Phase::Trial && s.ph != Phase::Baseline {
    return;
  }
  if hard {
    c.eng.revertAll();
    if s.cfg.dnd {
      c.eng.dndApply();
    }
    lock(c, s, "thermal limit");
    logError!("thermal limit reached (cpu {:.1} gpu {:.1} battery {:.1} C): tweaks restored for this session", tc, tg, tb);
    return;
  }
  if soft && c.eng.activeCount() > 0 {
    let wasPinned = pinned(c);
    releasePins(c);
    if !wasPinned {
      if let Some(g) = backoffOrder.into_iter().find(|&g| c.eng.groupActive(g)) {
        c.eng.revertGroup(g);
        logSuccess!("thermal soft limit: backed off {}", groupNames[g]);
      }
    }
    lock(c, s, "thermal soft limit");
  }
}

fn applyDirect(c: &mut Ctx, s: &Session) -> usize {
  let groups = [gSoc, gCpuFloor, gCpuRate, gTopUclamp, gGpuFloor, gMemReclaim, gMemSwap, gIoReadAhead, gIoSched];
  let name = s.cfg.profile.clone();
  let pr = c.plan.profile(&name).clone();
  let perf = name == "performance";
  let level = if perf { 2 } else { (!c.plan.adaptive) as i32 };
  let mut applied = 0;
  for g in groups {
    if !c.plan.enabled[g] || !c.supported[g] || (g == gCpuRate && perf) {
      continue;
    }
    if g == gMemSwap {
      logSuccess!("memSwap left stock: swappiness changes only run as a measured trial (adaptive=1)");
      continue;
    }
    let (w, why) = if g == gSoc {
      (if level > 0 { socPlan(c, level) } else { Vec::new() }, String::new())
    } else {
      twPlan(c, g, &pr, !0)
    };
    if !why.is_empty() {
      logSuccess!("{} skipped: {}", groupNames[g], why);
    }
    let n = applyEach(c, g, &w, &mut 0);
    if n > 0 {
      logSuccess!("{} applied ({} writes)", groupNames[g], n);
    }
    applied += n;
  }
  if c.eng.blindCount() > 0 {
    logSuccess!("{} writes have no readback: accepted, not verified", c.eng.blindCount());
  }
  for x in c.eng.e.iter().filter(|x| x.active && x.blind) {
    logSuccess!("no readback: {} = {}", x.path, x.applied);
  }
  applied
}

fn lockReport(c: &Ctx) {
  for p in &c.topo.pol {
    let top = cpuTopKhz(p) as f64;
    let read = |f: &str| fsReadNum(&format!("{}/{}", p.dir, f));
    let (Some(lo), Some(hi)) = (read("scaling_min_freq"), read("scaling_max_freq")) else { continue };
    let cur = read("scaling_cur_freq").unwrap_or(0.0);
    if lo >= top && hi >= top {
      logSuccess!("CPU policy{} locked at {:.0} MHz, the supported maximum (now running {:.0} MHz)", p.id, top / 1000.0, cur / 1000.0);
    } else {
      logSuccess!("CPU policy{} runs {:.0} to {:.0} MHz, supported maximum is {:.0} MHz: the rest is held by this device", p.id, lo / 1000.0, hi / 1000.0, top / 1000.0);
    }
  }
  let g = &c.gpu;
  let Some(&last) = g.freqs.last().filter(|_| g.ok) else { return };
  let top = last as f64;
  let (Some(lo), Some(hi)) = (fsReadNum(&format!("{}/min_freq", g.dir)), fsReadNum(&format!("{}/max_freq", g.dir))) else { return };
  let cur = gpuCurHz(g);
  if lo >= top && hi >= top && cur > 0 && (cur as f64) < top {
    logSuccess!("GPU limits set to {:.0} MHz but it runs at {:.0} MHz: the lock is not effective on this device", top / 1e6, cur as f64 / 1e6);
  } else if lo >= top && hi >= top {
    logSuccess!("GPU locked at {:.0} MHz, the supported maximum", hi / 1e6);
  } else {
    logSuccess!("GPU runs {:.0} to {:.0} MHz, supported maximum is {:.0} MHz: the rest is held by this device", lo / 1e6, hi / 1e6, top / 1e6);
  }
}

fn directApply(c: &mut Ctx, s: &mut Session, now: i64) {
  if !s.cleaned {
    s.cleaned = true;
    c.apps.clean(&c.plan, &s.pkg);
  }
  if applyDirect(c, s) == 0 {
    finish(c, s, VerState::Unavailable, "nothing could be applied");
    return;
  }
  c.apps.boost(&c.plan, s.pid);
  let perf = s.cfg.profile == "performance";
  if perf {
    lockReport(c);
    s.lockRepAt = now + 10000;
  }
  s.ver = if perf { VerState::Max } else { VerState::Applied };
  s.sampled = false;
  s.checkWin = now;
  s.ph = Phase::Steady;
}

fn shown(v: f64) -> String {
  if v.is_nan() { "n/a".to_string() } else { format!("{:.1}", v) }
}

fn logWindow(s: &Session) {
  let w = &s.last;
  let found: String = (0..fnCount).filter(|&f| s.fnd.on[f]).map(|f| format!(" {}", findingNames[f])).collect();
  logSuccess!(
    "frames {:.1} fps p50 {:.1} p95 {:.1} p99 {:.1} period {:.1} ms jank {:.1}% freezes {} | temp cpu {} gpu {} bat {} | gpuLoad {} memStall {} |{}",
    w.fr.fps, w.fr.p50, w.fr.p95, w.fr.p99, w.fr.periodMs, w.fr.jankPct, w.fr.freezes, shown(w.tCpu), shown(w.tGpu), shown(w.tBat),
    shown(w.gpuUtil), shown(w.memPsiSome), if found.is_empty() { " no bottleneck" } else { clip(&found, 95) }
  );
}

fn logContext(c: &Ctx, s: &Session) {
  let hz = gpuCurHz(&c.gpu);
  let na = |p: String| fsRead(&p, 64).unwrap_or_else(|| "n/a".to_string());
  let on = na("/sys/devices/system/cpu/online".to_string());
  let bg: String = s.last.bg.iter().map(|b| format!(" {} {:.0}%", b.comm, b.cpuPct)).collect();
  let g = &c.gpu;
  if g.ok {
    logSuccess!(
      "gpu pin: governor {}, min {}, max {}, table top {}, table steps {}",
      na(format!("{}/governor", g.dir)), na(format!("{}/min_freq", g.dir)), na(format!("{}/max_freq", g.dir)),
      g.freqs.last().copied().unwrap_or(0), g.freqs.len()
    );
  }
  logSuccess!(
    "context: cores online {} | top background{} | gpu load from {}{}, clock {} MHz from {}",
    on, bg, if g.utilPath.is_empty() { "none" } else { &g.utilPath }, if g.live { "" } else { " (never above 0)" },
    if hz > 0 { hz / 1000000 } else { -1 }, if g.freqPath.is_empty() { "none" } else { &g.freqPath }
  );
}

fn openWindow(c: &mut Ctx, s: &mut Session, now: i64) {
  let (a, acc) = anaWindowBegin(c, s.pid);
  s.a = a;
  s.acc = acc;
  s.winOpen = true;
  s.winStart = now;
}

// Ticks the open window and returns its stats once it is complete.
fn closeWindow(c: &mut Ctx, s: &mut Session, now: i64) -> Option<WinStats> {
  anaWindowTick(c, &mut s.acc, &s.pkg, s.pid);
  if now - s.winStart < c.plan.windowSec * 1000 {
    return None;
  }
  let w = anaWindowEnd(c, &s.pkg, &s.a, &mut s.acc, s.pid);
  s.winOpen = false;
  Some(w)
}

fn measure(c: &mut Ctx, s: &mut Session, now: i64) {
  if !s.winOpen {
    openWindow(c, s, now);
    return;
  }
  let Some(w) = closeWindow(c, s, now) else { return };
  s.last = w;
  s.fnd = anaClassify(c, &s.last);
  let idle = s.last.hot.first().map(|h| h.cpuPct < idleHotPct).unwrap_or(false);
  if s.last.fr.ok {
    if !idle && !s.refStats.fr.ok {
      s.refStats = s.last.clone();
    }
    logWindow(s);
    logContext(c, s);
  }
  s.checkWin = now;
  if !s.last.fr.ok {
    s.measures += 1;
    if s.measures < 2 {
      return;
    }
  }
  s.sampled = !idle;
  let why = if !s.last.fr.ok {
    "frame data unavailable"
  } else if idle {
    "light load sample, measuring again later"
  } else {
    ""
  };
  finish(c, s, s.ver, why);
}

fn baseline(c: &mut Ctx, s: &mut Session, now: i64) {
  if !s.winOpen {
    if s.baseStart == 0 {
      s.baseStart = now;
    }
    openWindow(c, s, now);
    return;
  }
  let Some(w) = closeWindow(c, s, now) else { return };
  s.last = w;
  if s.last.fr.ok && s.last.fr.count >= c.plan.minFrames {
    s.base[s.nBase] = s.last.clone();
    s.nBase += 1;
  }
  if s.nBase < 2 {
    if now - s.baseStart > c.plan.maxBaselineSec * 1000 {
      if c.plan.unverified {
        applyDirect(c, s);
        finish(c, s, VerState::Unverified, "frame data unavailable, applied profile defaults without frame verification");
      } else {
        logError!("frame data unavailable for {}: tweaks not applied (cannot verify)", s.pkg);
        finish(c, s, VerState::Unavailable, "");
      }
    }
    return;
  }
  s.refStats = anaMean(&s.base[0], &s.base[1]);
  let (a, b, r) = (&s.base[0].fr, &s.base[1].fr, &s.refStats.fr);
  s.noiseP95 = (a.p95 - b.p95).abs() / if r.p95 > 0.0 { r.p95 } else { 1.0 };
  s.noiseFps = (a.fps - b.fps).abs() / if r.fps > 0.0 { r.fps } else { 1.0 };
  s.noiseJank = (a.jankPct - b.jankPct).abs();
  s.fnd = anaClassify(c, &s.refStats);
  if anaTargetMet(c, &s.refStats) {
    finish(c, s, VerState::NotNeeded, "target met (no tweaks needed)");
    return;
  }
  s.cand = anaCandidates(c, &s.fnd, s.cfg.thermal);
  if s.cand.is_empty() {
    let why = if s.fnd.on[fnThermal] && !s.cfg.thermal {
      "thermally limited: no tweaks applied (hardware protection respected)"
    } else {
      "no tunable bottleneck found: no tweaks applied"
    };
    finish(c, s, VerState::NotNeeded, why);
    return;
  }
  s.ph = Phase::Trial;
  s.ci = 0;
  s.trialStep = 0;
}

fn trial(c: &mut Ctx, s: &mut Session, now: i64) {
  if s.lockout {
    return;
  }
  if s.ci >= s.cand.len() {
    finish(c, s, if s.nKept > 0 { VerState::Verified } else { VerState::NoGain }, "");
    logSuccess!("{} tuning finished: {} kept, {} reverted", s.pkg, s.nKept, s.res.len().saturating_sub(s.nKept));
    return;
  }
  let g = s.cand[s.ci];
  if s.trialStep == 0 {
    let pr = c.plan.profile(&s.cfg.profile).clone();
    let mask = if s.fnd.cluMask != 0 { s.fnd.cluMask } else { !0 };
    let (w, why) = twPlan(c, g, &pr, mask);
    if w.is_empty() {
      logSuccess!("skipped {}: {}", groupNames[g], if why.is_empty() { "nothing to change" } else { &why });
      s.ci += 1;
      return;
    }
    match c.eng.applyGroup(g, &w) {
      Ok(0) => {
        logSuccess!("skipped {}: values already at target", groupNames[g]);
        s.ci += 1;
      }
      Err(e) => {
        logError!("apply {} failed: {}", groupNames[g], e);
        s.ci += 1;
      }
      Ok(_) => {
        s.stepStart = now;
        s.trialStep = 1;
      }
    }
    return;
  }
  if s.trialStep == 1 {
    if now - s.stepStart >= c.plan.settleSec * 1000 {
      openWindow(c, s, now);
      s.trialStep = 2;
    }
    return;
  }
  let Some(aft) = closeWindow(c, s, now) else { return };
  s.last = aft.clone();
  let (v, d) = anaVerdict(c, &s.refStats, &aft, s.noiseP95, s.noiseFps, s.noiseJank, s.cfg.thermal);
  let note = format!("p95 {:+.1}% fps {:+.1}% jank {:+.1}pt", d.p95Pct * 100.0, d.fpsPct * 100.0, d.jankPts);
  if s.res.len() < maxCand {
    s.res.push(TrialRes {
      group: g,
      v,
      p95a: s.refStats.fr.p95,
      p95b: aft.fr.p95,
      fpsa: s.refStats.fr.fps,
      fpsb: aft.fr.fps,
      note: note.clone(),
    });
  }
  if v == Verdict::Improved {
    s.nKept += 1;
    s.refStats = aft;
    logSuccess!("kept {}: {}", groupNames[g], note);
  } else {
    c.eng.revertGroup(g);
    let why = match v {
      Verdict::Regressed => "regressed",
      Verdict::Neutral => "no measurable gain",
      _ => "inconclusive",
    };
    logSuccess!("reverted {} ({}): {}", groupNames[g], why, note);
  }
  s.ci += 1;
  s.trialStep = 0;
}

fn cooled(c: &Ctx) -> bool {
  let m = c.plan.softMarginC + 1.0;
  !(c.therm.cpuTemp() >= c.plan.limCpuC - m) && !(c.therm.gpuTemp() >= c.plan.limGpuC - m) && c.therm.batTemp() < c.plan.limBatC - m
}

fn resume(c: &mut Ctx, s: &mut Session, now: i64) {
  revertTweaks(c, s.cfg.thermal);
  if s.cfg.dnd {
    c.eng.dndApply();
  }
  s.resetTuning();
  s.lockout = false;
  s.lockWhy.clear();
  s.ph = Phase::Warmup;
  s.ver = VerState::Pending;
  s.phStart = now;
  if s.cfg.thermal {
    thermalOn(c, s);
    logSuccess!("Disable Thermal Throttling is on: temperature lock lifted");
  } else {
    logSuccess!("thermal: cooled down, applying again");
  }
}

fn step(c: &mut Ctx, s: &mut Session, now: i64) {
  guard(c, s);
  if s.lockout && s.cfg.tweaks && c.plan.loaded && (s.cfg.thermal || (now - s.lockAt >= cooldownMs && cooled(c))) {
    resume(c, s, now);
  }
  s.overrides += c.eng.reassert();
  if now - s.checkAt >= checkMs {
    s.checkAt = now;
    if s.lockRepAt != 0 && now >= s.lockRepAt {
      s.lockRepAt = 0;
      lockReport(c);
    }
    thermalHold(c, s, now);
    if !s.watch.away {
      sampleGameMemory(s);
      c.apps.memTick(&c.plan, &s.pkg, now);
    }
  }
  if s.watch.away {
    s.winOpen = false;
    if s.trialStep == 2 {
      s.trialStep = 1;
    }
    return;
  }
  if c.plan.timeline {
    let t = c.therm.cpuTemp();
    c.timeline.tick(&s.pkg, t, now);
    if let Some(v) = c.timeline.fresh.take() {
      crate::report::add(c, s, v, now);
    }
  }
  if !s.cfg.tweaks {
    return;
  }
  let direct = !c.plan.adaptive || s.cfg.profile != "balanced";
  if s.ph == Phase::Steady && !s.lockout && c.plan.loaded && direct {
    let wait = if s.sampled { c.plan.remeasureSec } else { c.plan.firstSampleSec };
    if wait > 0 && now - s.checkWin >= wait * 1000 {
      if c.apps.level() < 2 {
        s.ph = Phase::Measure;
        s.measures = 0;
      } else if !s.gateNoted {
        s.gateNoted = true;
        logSuccess!("analysis window delayed: memory pressure is High or Critical");
      }
    }
  }
  match s.ph {
    Phase::Warmup => {
      if direct {
        directApply(c, s, now);
      } else if now - s.phStart >= c.plan.warmupSec * 1000 {
        s.ph = Phase::Baseline;
        s.baseStart = 0;
      }
    }
    Phase::Measure => measure(c, s, now),
    Phase::Baseline => baseline(c, s, now),
    Phase::Trial => trial(c, s, now),
    _ => {}
  }
}

// Returns the fg snapshot so downscale and refresh can tick on it.
pub fn sesDetect(c: &mut Ctx, s: &mut Session, now: i64) -> Fg {
  if s.active && !c.games.find(&s.pkg).map(Game::wanted).unwrap_or(false) {
    sesStop(c, s, "removed from game list");
  }
  if !s.active && c.eng.activeCount() > 0 && now - s.checkAt >= retryMs {
    s.checkAt = now;
    if c.eng.revertAll() == 0 {
      logSuccess!("pending restore completed");
    }
  }
  let fg = fgDetect();
  c.fgSource = fg.source.clone();
  s.fgPkg = fg.app.iter().find(|a| a.adj <= 0).map(|a| a.pkg.clone()).unwrap_or_default();
  fg
}

pub fn sesTick(c: &mut Ctx, s: &mut Session, fg: &Fg, now: i64) -> i64 {
  let gi = fgPickGame(fg, &c.games);
  if !s.active {
    match gi {
      Some(i) => {
        s.seen += 1;
        if s.seen >= 2 {
          sesStart(c, s, &fg.app[i], now);
        }
      }
      None => s.seen = 0,
    }
  } else {
    match gi.filter(|&i| fg.app[i].pkg == s.pkg) {
      Some(i) => {
        s.watch = ExitWatch::default();
        s.pid = fg.app[i].pid;
        sesSync(c, s, now);
      }
      None => {
        let why = fgWatchAway(&c.plan, &mut c.screen, &mut s.watch, &s.pkg, s.pid, gi.is_some(), now);
        if why != 0 {
          sesStop(c, s, fgExitName(why));
        }
      }
    }
  }
  if s.active {
    step(c, s, now);
  }
  if !s.active {
    return c.plan.idleMs;
  }
  if s.winOpen || matches!(s.ph, Phase::Trial | Phase::Baseline | Phase::Measure) { c.plan.sampleMs } else { 1000 }
}
