// analysis.rs
//
// By Jv3xz0

use crate::config::PlanCfg;
use crate::cpu::*;
use crate::frame::*;
use crate::sysmon::*;
use crate::util::*;
use crate::Ctx;

pub const gCpuFloor: usize = 0;
pub const gCpuRate: usize = 1;
pub const gTopUclamp: usize = 2;
pub const gGpuFloor: usize = 3;
pub const gMemReclaim: usize = 4;
pub const gMemSwap: usize = 5;
pub const gIoReadAhead: usize = 6;
pub const gIoSched: usize = 7;
pub const gSoc: usize = 8;
pub const gThermal: usize = 9;
pub const gCount: usize = 10;
pub const maxCand: usize = 8;

pub const groupNames: [&str; gCount] = [
  "cpuFloor", "cpuRate", "topUclamp", "gpuFloor", "memReclaim", "memSwap", "ioReadAhead", "ioScheduler", "socBoost", "thermalControl",
];

pub const fnDvfsLag: usize = 0;
pub const fnPlacement: usize = 1;
pub const fnSchedLatency: usize = 2;
pub const fnGpuFreqLag: usize = 3;
pub const fnGpuBound: usize = 4;
pub const fnGpuSaturated: usize = 5;
pub const fnMemReclaim: usize = 6;
pub const fnMemSwap: usize = 7;
pub const fnIoLatency: usize = 8;
pub const fnIoInterference: usize = 9;
pub const fnThermal: usize = 10;
pub const fnIrq: usize = 11;
pub const fnCount: usize = 12;

pub const findingNames: [&str; fnCount] = [
  "cpuDvfsLag", "threadPlacement", "schedLatency", "gpuFreqLag", "gpuBound", "gpuSaturated", "memReclaim", "memSwap", "ioLatency",
  "ioInterference", "thermal", "irqSkew",
];

#[derive(Default)]
pub struct Snap {
  t: i64,
  cs: CpuStat,
  psi: PsiSet,
  vm: VmStat,
  blk: BlkStat,
  irq: IrqSnap,
  thr: Vec<Thr>,
  tis: Vec<Vec<(i64, u64)>>,
  procs: Vec<Proc>,
}

#[derive(Default)]
pub struct WinAcc {
  gpuUtilN: u32,
  gpuFreqN: u32,
  cluN: u32,
  gpuUtilSum: f64,
  gpuFreqPctSum: f64,
  cluFreqPctSum: [f64; maxPolicies],
  tCpuMax: f64,
  tGpuMax: f64,
  tBatMax: f64,
  place: Vec<Place>,
  frames: FrameAcc,
}

#[derive(Default, Clone)]
pub struct HotThr {
  pub comm: String,
  pub cpuPct: f64,
  pub waitUs: f64,
  pub bigShare: f64,
}

#[derive(Default, Clone)]
pub struct BgProc {
  pub comm: String,
  pub cpuPct: f64,
}

#[derive(Default, Clone)]
pub struct WinStats {
  pub dt: f64,
  pub nClu: usize,
  pub thermalClamp: i64,
  pub coreUtil: [f64; maxCpus],
  pub cluUtil: [f64; maxPolicies],
  pub cluMaxCore: [f64; maxPolicies],
  pub cluFreqPct: [f64; maxPolicies],
  pub cpuPsi: f64,
  pub memPsiSome: f64,
  pub memPsiFull: f64,
  pub ioPsiSome: f64,
  pub ioPsiFull: f64,
  pub allocstall: f64,
  pub swapPages: f64,
  pub refaults: f64,
  pub directScan: f64,
  pub ioAwaitMs: f64,
  pub ioUtilPct: f64,
  pub ioReadShare: f64,
  pub ioIops: f64,
  pub gpuUtil: f64,
  pub gpuFreqPct: f64,
  pub tCpu: f64,
  pub tGpu: f64,
  pub tBat: f64,
  pub bgCpuPct: f64,
  pub irqPerSec: f64,
  pub irqSkew: f64,
  pub irqTop: String,
  pub hot: Vec<HotThr>,
  pub bg: Vec<BgProc>,
  pub fr: FrameStats,
}

#[derive(Default, Clone)]
pub struct Findings {
  pub on: [bool; fnCount],
  pub score: [f64; fnCount],
  pub cluMask: u32,
  pub ran: bool,
}

#[derive(Clone, Copy, PartialEq)]
pub enum Verdict {
  Improved,
  Neutral,
  Regressed,
  Inconclusive,
}

impl Verdict {
  pub fn name(self) -> &'static str {
    match self {
      Verdict::Improved => "improved",
      Verdict::Neutral => "neutral",
      Verdict::Regressed => "regressed",
      Verdict::Inconclusive => "inconclusive",
    }
  }
}

#[derive(Default)]
pub struct Delta {
  pub p95Pct: f64,
  pub fpsPct: f64,
  pub jankPts: f64,
}

fn snapRead(c: &Ctx, pid: i64) -> Snap {
  Snap {
    t: nowMs(),
    cs: cpuStatRead().unwrap_or_default(),
    psi: psiRead().0,
    vm: vmRead(),
    blk: c.blk.name.get(c.blk.primary).map(|n| ioRead(n)).unwrap_or_default(),
    irq: irqRead(),
    thr: thrRead(pid),
    tis: c.topo.pol.iter().map(cpuTisRead).collect(),
    procs: procScan(),
  }
}

pub fn anaWindowBegin(c: &mut Ctx, pid: i64) -> (Snap, WinAcc) {
  let mut acc = WinAcc { tCpuMax: f64::NAN, tGpuMax: f64::NAN, tBatMax: f64::NAN, ..WinAcc::default() };
  acc.frames.last = nowMs() * 1_000_000;
  c.frame.begin(&mut acc.frames);
  (snapRead(c, pid), acc)
}

pub fn anaWindowTick(c: &mut Ctx, acc: &mut WinAcc, pkg: &str, pid: i64) {
  let u = gpuUtil(&mut c.gpu);
  let hz = gpuCurHz(&c.gpu);
  frameSample(pkg, &mut acc.frames);
  if !u.is_nan() {
    acc.gpuUtilSum += u;
    acc.gpuUtilN += 1;
  }
  if hz > 0 && c.gpu.maxHz > 0 {
    acc.gpuFreqPctSum += 100.0 * hz as f64 / c.gpu.maxHz as f64;
    acc.gpuFreqN += 1;
  }
  for (i, p) in c.topo.pol.iter().enumerate() {
    let k = cpuCurKhz(p);
    if k > 0 {
      acc.cluFreqPctSum[i] += 100.0 * k as f64 / p.maxKhz as f64;
    }
  }
  acc.cluN += 1;
  acc.tCpuMax = acc.tCpuMax.max(c.therm.cpuTemp());
  acc.tGpuMax = acc.tGpuMax.max(c.therm.gpuTemp());
  acc.tBatMax = acc.tBatMax.max(c.therm.batTemp());
  thrPlaceSample(pid, &mut acc.place, &c.topo);
}

fn stallPct(a: u64, b: u64, dt: f64, ok: bool) -> f64 {
  if ok && dt > 0.0 && b >= a { 100.0 * (b - a) as f64 / (dt * 1e6) } else { f64::NAN }
}

fn rate(a: u64, b: u64, dt: f64, ok: bool) -> f64 {
  if ok && dt > 0.0 && b >= a { (b - a) as f64 / dt } else { f64::NAN }
}

fn hotThreads(a: &Snap, b: &Snap, place: &[Place], dt: f64, o: &mut WinStats) {
  for t in &b.thr {
    let Some(p) = a.thr.iter().find(|x| x.tid == t.tid).filter(|p| t.ticks >= p.ticks) else { continue };
    let cpuPct = (t.ticks - p.ticks) as f64 / dt;
    let waitUs = if t.slices > p.slices && t.waitNs >= p.waitNs {
      (t.waitNs - p.waitNs) as f64 / (t.slices - p.slices) as f64 / 1000.0
    } else {
      f64::NAN
    };
    let bigShare = place.iter().find(|x| x.tid == t.tid && x.hits > 0).map(|x| x.big as f64 / x.hits as f64).unwrap_or(f64::NAN);
    let k = o.hot.iter().position(|h| h.cpuPct < cpuPct).unwrap_or(o.hot.len());
    if k < 3 {
      o.hot.insert(k, HotThr { comm: t.comm.clone(), cpuPct, waitUs, bigShare });
      o.hot.truncate(3);
    }
  }
}

fn bgProcs(a: &Snap, b: &Snap, pid: i64, dt: f64, o: &mut WinStats) {
  let mut total = 0.0;
  for p in b.procs.iter().filter(|p| p.pid != pid) {
    let Some(q) = a.procs.iter().find(|x| x.pid == p.pid).filter(|q| p.ticks >= q.ticks) else { continue };
    let cpuPct = (p.ticks - q.ticks) as f64 / dt;
    total += cpuPct;
    let k = o.bg.iter().position(|h| h.cpuPct < cpuPct).unwrap_or(o.bg.len());
    if k < 3 {
      o.bg.insert(k, BgProc { comm: p.comm.clone(), cpuPct });
      o.bg.truncate(3);
    }
  }
  o.bgCpuPct = total;
}

fn irqStats(a: &Snap, b: &Snap, dt: f64, o: &mut WinStats) {
  o.irqPerSec = f64::NAN;
  o.irqSkew = f64::NAN;
  if !a.irq.ok || !b.irq.ok || dt <= 0.0 {
    return;
  }
  let (mut sum, mut mx, mut cnt, mut best) = (0.0, 0.0, 0, 0u64);
  for (x, y) in a.irq.cpu.iter().zip(&b.irq.cpu) {
    let d = y.saturating_sub(*x) as f64;
    sum += d;
    mx = f64::max(mx, d);
    if d > 0.0 {
      cnt += 1;
    }
  }
  o.irqPerSec = sum / dt;
  if cnt > 0 && sum > 0.0 {
    o.irqSkew = mx / (sum / b.irq.cpu.len() as f64);
  }
  for i in 0..b.irq.tot.len().min(a.irq.tot.len()) {
    if a.irq.names[i] == b.irq.names[i] && b.irq.tot[i] >= a.irq.tot[i] && b.irq.tot[i] - a.irq.tot[i] > best {
      best = b.irq.tot[i] - a.irq.tot[i];
      o.irqTop = b.irq.names[i].clone();
    }
  }
}

pub fn anaWindowEnd(c: &mut Ctx, pkg: &str, a: &Snap, acc: &mut WinAcc, pid: i64) -> WinStats {
  c.frame.end(pkg, &mut acc.frames);
  let b = snapRead(c, pid);
  let mut o = WinStats::default();
  let dt = (b.t - a.t) as f64 / 1000.0;
  o.dt = dt;
  o.nClu = c.topo.pol.len();
  o.coreUtil = cpuUtil(&a.cs, &b.cs);
  for (i, p) in c.topo.pol.iter().enumerate() {
    let (mut sum, mut mx, mut cnt) = (0.0, f64::NAN, 0);
    for &k in &p.cpus {
      let u = o.coreUtil[k];
      if u.is_nan() {
        continue;
      }
      sum += u;
      cnt += 1;
      mx = u.max(mx);
    }
    o.cluUtil[i] = if cnt > 0 { sum / cnt as f64 } else { f64::NAN };
    o.cluMaxCore[i] = mx;
    let avg = cpuTisAvgKhz(&a.tis[i], &b.tis[i]);
    o.cluFreqPct[i] = if !avg.is_nan() && p.maxKhz > 0 {
      100.0 * avg / p.maxKhz as f64
    } else if acc.cluN > 0 {
      acc.cluFreqPctSum[i] / acc.cluN as f64
    } else {
      f64::NAN
    };
    let mxk = fsReadNum(&format!("{}/scaling_max_freq", p.dir)).unwrap_or(0.0);
    if mxk > 0.0 && mxk < 0.9 * p.maxKhz as f64 {
      o.thermalClamp += 1;
    }
  }
  let (x, y) = (&a.psi, &b.psi);
  o.cpuPsi = stallPct(x.cpu.someUs, y.cpu.someUs, dt, x.cpu.ok && y.cpu.ok);
  o.memPsiSome = stallPct(x.mem.someUs, y.mem.someUs, dt, x.mem.ok && y.mem.ok);
  o.memPsiFull = stallPct(x.mem.fullUs, y.mem.fullUs, dt, x.mem.ok && y.mem.ok);
  o.ioPsiSome = stallPct(x.io.someUs, y.io.someUs, dt, x.io.ok && y.io.ok);
  o.ioPsiFull = stallPct(x.io.fullUs, y.io.fullUs, dt, x.io.ok && y.io.ok);
  let vmOk = a.vm.ok && b.vm.ok;
  o.allocstall = rate(a.vm.allocstall, b.vm.allocstall, dt, vmOk);
  o.directScan = rate(a.vm.pgscanDirect, b.vm.pgscanDirect, dt, vmOk);
  o.refaults = rate(a.vm.refault, b.vm.refault, dt, vmOk);
  o.swapPages = rate(a.vm.pswpin + a.vm.pswpout, b.vm.pswpin + b.vm.pswpout, dt, vmOk);
  o.ioAwaitMs = f64::NAN;
  o.ioUtilPct = f64::NAN;
  o.ioReadShare = f64::NAN;
  o.ioIops = f64::NAN;
  if a.blk.ok && b.blk.ok && dt > 0.0 {
    let d = |p: u64, q: u64| q.saturating_sub(p) as f64;
    let r = d(a.blk.rIos, b.blk.rIos);
    let w = d(a.blk.wIos, b.blk.wIos);
    let ticks = d(a.blk.rTicks, b.blk.rTicks) + d(a.blk.wTicks, b.blk.wTicks);
    o.ioIops = (r + w) / dt;
    o.ioAwaitMs = if r + w > 0.0 { ticks / (r + w) } else { 0.0 };
    o.ioUtilPct = 100.0 * d(a.blk.ioTicks, b.blk.ioTicks) / (dt * 1000.0);
    o.ioReadShare = if r + w > 0.0 { r / (r + w) } else { 0.5 };
  }
  o.gpuUtil = if acc.gpuUtilN > 0 { acc.gpuUtilSum / acc.gpuUtilN as f64 } else { f64::NAN };
  o.gpuFreqPct = if acc.gpuFreqN > 0 { acc.gpuFreqPctSum / acc.gpuFreqN as f64 } else { f64::NAN };
  o.tCpu = acc.tCpuMax;
  o.tGpu = acc.tGpuMax;
  o.tBat = acc.tBatMax;
  hotThreads(a, &b, &acc.place, dt, &mut o);
  bgProcs(a, &b, pid, dt, &mut o);
  irqStats(a, &b, dt, &mut o);
  o.fr = frameStatsCompute(&acc.frames);
  if !o.gpuUtil.is_nan() && o.gpuUtil < 1.0 && o.fr.ok && o.fr.fps >= 20.0 {
    o.gpuUtil = f64::NAN;
    c.gpu.doubt = true;
  }
  o
}

fn m2(x: f64, y: f64) -> f64 {
  if x.is_nan() {
    y
  } else if y.is_nan() {
    x
  } else {
    (x + y) / 2.0
  }
}

pub fn anaMean(a: &WinStats, b: &WinStats) -> WinStats {
  let mut o = b.clone();
  o.dt = a.dt + b.dt;
  o.coreUtil = std::array::from_fn(|i| m2(a.coreUtil[i], b.coreUtil[i]));
  o.cluUtil = std::array::from_fn(|i| m2(a.cluUtil[i], b.cluUtil[i]));
  o.cluMaxCore = std::array::from_fn(|i| m2(a.cluMaxCore[i], b.cluMaxCore[i]));
  o.cluFreqPct = std::array::from_fn(|i| m2(a.cluFreqPct[i], b.cluFreqPct[i]));
  o.cpuPsi = m2(a.cpuPsi, b.cpuPsi);
  o.memPsiSome = m2(a.memPsiSome, b.memPsiSome);
  o.memPsiFull = m2(a.memPsiFull, b.memPsiFull);
  o.ioPsiSome = m2(a.ioPsiSome, b.ioPsiSome);
  o.ioPsiFull = m2(a.ioPsiFull, b.ioPsiFull);
  o.allocstall = m2(a.allocstall, b.allocstall);
  o.swapPages = m2(a.swapPages, b.swapPages);
  o.refaults = m2(a.refaults, b.refaults);
  o.directScan = m2(a.directScan, b.directScan);
  o.ioAwaitMs = m2(a.ioAwaitMs, b.ioAwaitMs);
  o.ioUtilPct = m2(a.ioUtilPct, b.ioUtilPct);
  o.ioReadShare = m2(a.ioReadShare, b.ioReadShare);
  o.ioIops = m2(a.ioIops, b.ioIops);
  o.gpuUtil = m2(a.gpuUtil, b.gpuUtil);
  o.gpuFreqPct = m2(a.gpuFreqPct, b.gpuFreqPct);
  o.tCpu = a.tCpu.max(b.tCpu);
  o.tGpu = a.tGpu.max(b.tGpu);
  o.tBat = a.tBat.max(b.tBat);
  o.bgCpuPct = m2(a.bgCpuPct, b.bgCpuPct);
  o.irqPerSec = m2(a.irqPerSec, b.irqPerSec);
  o.irqSkew = m2(a.irqSkew, b.irqSkew);
  o.thermalClamp = a.thermalClamp.max(b.thermalClamp);
  let mid = |x: f64, y: f64| (x + y) / 2.0;
  o.fr.fps = mid(a.fr.fps, b.fr.fps);
  o.fr.avgMs = mid(a.fr.avgMs, b.fr.avgMs);
  o.fr.p50 = mid(a.fr.p50, b.fr.p50);
  o.fr.p90 = mid(a.fr.p90, b.fr.p90);
  o.fr.p95 = mid(a.fr.p95, b.fr.p95);
  o.fr.p99 = mid(a.fr.p99, b.fr.p99);
  o.fr.maxMs = a.fr.maxMs.max(b.fr.maxMs);
  o.fr.jankPct = mid(a.fr.jankPct, b.fr.jankPct);
  o.fr.bigJankPct = mid(a.fr.bigJankPct, b.fr.bigJankPct);
  o.fr.freezes = a.fr.freezes.max(b.fr.freezes);
  o.fr.count = (a.fr.count + b.fr.count) / 2;
  o.fr.ok = a.fr.ok && b.fr.ok;
  o
}

// NaN compares false, which is what both helpers need.
fn ge(v: f64, lim: f64) -> bool {
  v >= lim
}

fn le(v: f64, lim: f64) -> bool {
  v <= lim
}

pub fn anaClassify(c: &Ctx, w: &WinStats) -> Findings {
  let th = &c.plan.th;
  let mut f = Findings { ran: true, ..Findings::default() };
  for i in 0..c.topo.pol.len().min(w.nClu) {
    if ge(w.cluMaxCore[i], th.dvfsUtilPct) && le(w.cluFreqPct[i], th.dvfsFreqPct) {
      f.cluMask |= 1 << i;
      f.on[fnDvfsLag] = true;
      f.score[fnDvfsLag] += w.cluMaxCore[i];
    }
  }
  if c.topo.pol.len() >= 2 {
    for h in &w.hot {
      if h.cpuPct >= th.placementHotPct && h.bigShare < th.placementBigShare {
        f.on[fnPlacement] = true;
        f.score[fnPlacement] += h.cpuPct;
      }
    }
  }
  if let Some(h) = w.hot.first() {
    if h.cpuPct >= th.placementHotPct && ge(h.waitUs, th.schedWaitUs) {
      f.on[fnSchedLatency] = true;
      f.score[fnSchedLatency] = h.waitUs;
    }
  }
  if ge(w.gpuUtil, th.gpuBusyPct) {
    f.on[fnGpuBound] = true;
    f.score[fnGpuBound] = w.gpuUtil;
    if le(w.gpuFreqPct, th.gpuLagFreqPct) {
      f.on[fnGpuFreqLag] = true;
    }
    if ge(w.gpuFreqPct, th.gpuSatFreqPct) {
      f.on[fnGpuSaturated] = true;
    }
  }
  if ge(w.allocstall, th.allocstallPerSec) || ge(w.memPsiFull, th.memFullPct) || (ge(w.memPsiSome, th.memPsiPct) && ge(w.directScan, 1.0)) {
    f.on[fnMemReclaim] = true;
    f.score[fnMemReclaim] = w.allocstall;
  }
  if ge(w.swapPages, th.swapPagesPerSec) {
    f.on[fnMemSwap] = true;
    f.score[fnMemSwap] = w.swapPages;
  }
  if ge(w.ioPsiSome, th.ioPsiPct) || ge(w.ioAwaitMs, th.ioAwaitMs) {
    if w.ioReadShare.is_nan() || w.ioReadShare >= 0.5 {
      f.on[fnIoLatency] = true;
    } else {
      f.on[fnIoInterference] = true;
    }
    f.score[fnIoLatency] = w.ioAwaitMs;
    f.score[fnIoInterference] = w.ioAwaitMs;
  }
  if w.thermalClamp > 0 || nearLimit(&c.plan, w) {
    f.on[fnThermal] = true;
  }
  if ge(w.irqSkew, th.irqSkew) && ge(w.irqPerSec, 2000.0) {
    f.on[fnIrq] = true;
  }
  f
}

fn nearLimit(p: &PlanCfg, w: &WinStats) -> bool {
  ge(w.tCpu, p.limCpuC - p.softMarginC) || ge(w.tGpu, p.limGpuC - p.softMarginC) || ge(w.tBat, p.limBatC - p.softMarginC)
}

pub fn anaCandidates(c: &Ctx, f: &Findings, thermalOff: bool) -> Vec<usize> {
  let mut cand = Vec::new();
  if f.on[fnThermal] && !thermalOff {
    return cand;
  }
  let mut add = |on: bool, g: usize| {
    if on && cand.len() < maxCand && c.plan.enabled[g] && c.supported[g] && !cand.contains(&g) {
      cand.push(g);
    }
  };
  add(f.on[fnDvfsLag], gCpuFloor);
  add(f.on[fnDvfsLag], gCpuRate);
  add(f.on[fnPlacement] || f.on[fnSchedLatency], gTopUclamp);
  add(f.on[fnGpuFreqLag], gGpuFloor);
  add(f.on[fnMemReclaim], gMemReclaim);
  add(f.on[fnMemSwap], gMemSwap);
  add(f.on[fnIoLatency], gIoReadAhead);
  add(f.on[fnIoInterference], gIoSched);
  cand.truncate(c.plan.maxTrials.max(0) as usize);
  cand
}

pub fn anaTargetMet(c: &Ctx, w: &WinStats) -> bool {
  let th = &c.plan.th;
  w.fr.ok && w.fr.fps >= th.targetFps * 0.92 && w.fr.jankPct <= th.targetJankPct && w.fr.bigJankPct <= 0.5 && w.fr.freezes == 0
}

#[allow(clippy::too_many_arguments)]
pub fn anaVerdict(c: &Ctx, r: &WinStats, aft: &WinStats, nP95: f64, nFps: f64, nJank: f64, thermalOff: bool) -> (Verdict, Delta) {
  let mP95 = f64::max(0.08, 2.0 * nP95);
  let mFps = f64::max(0.05, 2.0 * nFps);
  let mJank = f64::max(3.0, 2.0 * nJank);
  if !aft.fr.ok || !r.fr.ok || aft.fr.count < c.plan.minFrames || r.fr.p95 <= 0.0 || r.fr.fps <= 0.0 {
    return (Verdict::Inconclusive, Delta::default());
  }
  let d = Delta {
    p95Pct: (aft.fr.p95 - r.fr.p95) / r.fr.p95,
    fpsPct: (aft.fr.fps - r.fr.fps) / r.fr.fps,
    jankPts: aft.fr.jankPct - r.fr.jankPct,
  };
  let unstable = aft.memPsiFull - r.memPsiFull >= 1.0
    || aft.cpuPsi - r.cpuPsi >= 5.0
    || aft.fr.freezes > r.fr.freezes + 1
    || (!thermalOff && nearLimit(&c.plan, aft));
  let v = if d.p95Pct > mP95 || d.fpsPct < -mFps || d.jankPts > mJank || unstable {
    Verdict::Regressed
  } else if d.p95Pct < -mP95 || d.jankPts < -mJank || d.fpsPct > mFps {
    Verdict::Improved
  } else {
    Verdict::Neutral
  };
  (v, d)
}
