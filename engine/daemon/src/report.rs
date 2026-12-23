// report.rs
//
// By Jv3xz0

use crate::analysis::{findingNames, fnCount, gCount, groupNames};
use crate::cpu::{cpuCurKhz, cpuRoleName};
use crate::session::Session;
use crate::sysmon::{gpuCurHz, gpuUtil, memInfoRead, zramRatio};
use crate::util::*;
use crate::{jxVersion, Ctx};

const n: usize = 19;
const names: [&str; n] = [
  "fps", "worst frame ms", "cpu pressure %", "mem pressure %", "io pressure %", "swap pages/s", "refaults/s", "major faults/s",
  "direct scan/s", "alloc stalls/s", "cpu max cap %", "cpu clock %", "gpu load %", "gpu MHz", "cpu temp C", "battery temp C",
  "free ram MB", "game in ram MB", "game swapped MB",
];
const causes: [&str; 5] = ["CPU clock capped by system (thermal or power)", "memory shortage", "storage stall", "GPU at full load", "CPU contention"];
const maxSamples: usize = 4000;
const maxEpisodes: usize = 40;
const writeMs: i64 = 30000;
const keepMs: i64 = 300000;

type Sample = (i64, [f64; n]);

#[derive(Default)]
pub struct Report {
  pkg: String,
  date: String,
  start: i64,
  wall: i64,
  lastAt: i64,
  wroteAt: i64,
  data: Vec<Sample>,
}

impl Report {
  pub fn start(&mut self, pkg: &str, now: i64) {
    if self.pkg == pkg && now - self.lastAt < keepMs {
      return;
    }
    let date = shRun(&["date", "+%F %T %z"], 2000, 64).1.trim().to_string();
    *self = Report { pkg: pkg.to_string(), date, start: now, wall: wallSec(), lastAt: now, wroteAt: now, data: Vec::new() };
  }
}

pub fn path(c: &Ctx) -> String {
  format!("{}/BUGREPORT.txt", c.dataDir)
}

pub fn add(c: &mut Ctx, s: &Session, v: [f64; 10], now: i64) {
  let mut x = [f64::NAN; n];
  x[..10].copy_from_slice(&v);
  let (mut cap, mut clock, mut top) = (100.0, f64::NAN, 0);
  for p in c.topo.pol.iter().filter(|p| p.maxKhz > 0) {
    if let Some(hi) = fsReadNum(&format!("{}/scaling_max_freq", p.dir)) {
      cap = f64::min(cap, hi * 100.0 / p.maxKhz as f64);
    }
    if p.maxKhz >= top {
      top = p.maxKhz;
      let cur = cpuCurKhz(p);
      clock = if cur > 0 { cur as f64 * 100.0 / p.maxKhz as f64 } else { f64::NAN };
    }
  }
  let hz = gpuCurHz(&c.gpu);
  let mi = memInfoRead();
  x[10] = cap;
  x[11] = clock;
  x[12] = gpuUtil(&mut c.gpu);
  x[13] = if hz > 0 { hz as f64 / 1e6 } else { f64::NAN };
  x[14] = c.therm.cpuTemp();
  x[15] = c.therm.batTemp();
  if mi.ok {
    x[16] = mi.availKb as f64 / 1024.0;
  }
  if s.gameRssKb > 0 {
    x[17] = s.gameRssKb as f64 / 1024.0;
    x[18] = s.gameSwapKb as f64 / 1024.0;
  }
  let r = &mut c.report;
  r.lastAt = now;
  if r.data.len() >= maxSamples {
    r.data.remove(0);
  }
  r.data.push(((now - r.start) / 1000, x));
  if now - r.wroteAt >= writeMs {
    r.wroteAt = now;
    write(c, s, "running");
  }
}

fn signals(c: &Ctx, x: &[f64; n]) -> u8 {
  let th = &c.plan.th;
  let hit = [
    x[10] < 90.0,
    x[3] >= th.memPsiPct || x[5] >= th.swapPagesPerSec || x[9] >= th.allocstallPerSec,
    x[4] >= th.ioPsiPct,
    x[12] >= th.gpuBusyPct,
    x[2] >= 40.0,
  ];
  hit.iter().enumerate().filter(|h| *h.1).fold(0, |m, h| m | 1 << h.0)
}

fn slow(c: &Ctx, x: &[f64; n]) -> bool {
  x[1] >= 100.0 || x[0] < c.plan.th.targetFps * 0.75
}

fn causeText(m: u8) -> String {
  let found: Vec<&str> = (0..causes.len()).filter(|&i| m & (1 << i) != 0).map(|i| causes[i]).collect();
  if found.is_empty() { "no system signal (game side: loading, shaders, network)".to_string() } else { found.join(" + ") }
}

fn clock(sec: i64) -> String {
  format!("{}:{:02}", sec / 60, sec % 60)
}

fn num(v: f64) -> String {
  if v.is_nan() { "-".to_string() } else { format!("{:.0}", v) }
}

fn mean(set: &[&Sample], i: usize) -> f64 {
  let v: Vec<f64> = set.iter().map(|p| p.1[i]).filter(|v| !v.is_nan()).collect();
  if v.is_empty() { f64::NAN } else { v.iter().sum::<f64>() / v.len() as f64 }
}

fn row(x: &[f64; n], skip: usize) -> String {
  (skip..n).filter(|&i| !x[i].is_nan()).map(|i| format!("{} {}", names[i], num(x[i]))).collect::<Vec<_>>().join(", ")
}

fn device(c: &Ctx, out: &mut String) {
  let d = &c.dev;
  *out += &format!(
    "[DEVICE]\nmodel: {} {}\nandroid: {} (sdk {})\nkernel: {}\nsoc: {} {} {} {}\ngpu: {} {}, max {} MHz\n",
    d.brand, d.model, d.release, d.sdk, d.kernel, d.soc.name(), d.socName, d.socPlatform, d.hardware, d.gpuVendor, d.gpuName, c.gpu.maxHz / 1000000
  );
  for p in &c.topo.pol {
    let gov = fsRead(&format!("{}/scaling_governor", p.dir), 32).unwrap_or_default();
    *out += &format!("cpu{}: {} x{}, max {} MHz, governor {}\n", p.id, cpuRoleName(p.role), p.cpus.len(), p.maxKhz / 1000, gov.trim());
  }
  let mi = memInfoRead();
  *out += &format!("ram: {} MB, swap {} MB, zram ratio {}\n", mi.totalKb / 1024, mi.swapTotalKb / 1024, zramRatio().map(|v| format!("{:.1}", v)).unwrap_or_else(|| "-".to_string()));
}

fn events(c: &Ctx, out: &mut String) {
  let log = std::fs::read_to_string(format!("{}/jx.log", c.dataDir)).unwrap_or_default();
  let mut seen: Vec<(String, char, &str, i64, i64, u32)> = Vec::new();
  for line in log.lines() {
    let mut f = line.splitn(3, '\t');
    let (Some(t), Some(level), Some(msg)) = (f.next(), f.next(), f.next()) else { continue };
    let at = atoi(t) - c.report.wall;
    if at < 0 || msg.starts_with("freeze ") || msg.starts_with("frames ") {
      continue;
    }
    let level = level.chars().next().unwrap_or('S');
    let key: String = msg.chars().filter(|ch| !ch.is_ascii_digit()).collect();
    match seen.iter_mut().find(|e| e.0 == key && e.1 == level) {
      Some(e) => {
        e.4 = at;
        e.5 += 1;
      }
      None => seen.push((key, level, msg, at, at, 1)),
    }
  }
  seen.sort_by_key(|e| e.1 != 'E');
  *out += "\n[ERRORS AND EVENTS]\n";
  for (_, level, msg, first, last, count) in seen {
    let tag = if level == 'E' { "ERROR " } else { "" };
    let again = if count > 1 { format!(" (x{}, last {})", count, clock(last)) } else { String::new() };
    *out += &format!("{} {}{}{}\n", clock(first), tag, msg, again);
  }
}

pub fn write(c: &mut Ctx, s: &Session, state: &str) {
  let f = c.timeline.stats();
  let c = &*c;
  let r = &c.report;
  let mut out = format!("JX TWEAKS BUG REPORT\nversion: {}\nstate: {}\n\n", jxVersion, state);
  device(c, &mut out);
  if r.start == 0 {
    out += "\nNo match recorded yet.\n";
    fsWriteAtomic(&path(c), &out, false);
    return;
  }
  let g = &s.cfg;
  let dur = r.data.last().map(|p| p.0).unwrap_or(0);
  out += &format!(
    "\n[MATCH]\ngame: {}\nstarted: {}\nlength: {}\nprofile: {}, tweaks {}, dnd {}, thermal throttling off {}, downscale {}, refresh {}\n",
    r.pkg, r.date, clock(dur), g.profile, g.tweaks, g.dnd, g.thermal, g.downscale, g.refresh
  );
  let bad: Vec<&Sample> = r.data.iter().filter(|p| slow(c, &p.1)).collect();
  let good: Vec<&Sample> = r.data.iter().filter(|p| !slow(c, &p.1)).collect();
  out += &format!(
    "\n[RESULT]\nfps {:.1}, frame ms p50 {:.0} p95 {:.0} p99 {:.0}, frame period {:.1} ms, jank {:.1}%, freezes {}\nslow samples: {} of {} (1 sample = about 1.8s; slow = frame over 100 ms or fps under {:.0})\n",
    f.fps, f.p50, f.p95, f.p99, f.periodMs, f.jankPct, f.freezes, bad.len(), r.data.len(), c.plan.th.targetFps * 0.75
  );
  if r.data.is_empty() {
    out += "no frame samples captured\n";
  }
  if !bad.is_empty() {
    out += "\n[CAUSES] share of slow samples vs smooth samples showing each signal\n";
    let share = |set: &[&Sample], i: usize| if set.is_empty() { f64::NAN } else { set.iter().filter(|p| signals(c, &p.1) & (1 << i) != 0).count() as f64 * 100.0 / set.len() as f64 };
    for i in 0..causes.len() {
      out += &format!("{}: slow {}%, smooth {}%\n", causes[i], num(share(&bad, i)), num(share(&good, i)));
    }
    let none = bad.iter().filter(|p| signals(c, &p.1) == 0).count() * 100 / bad.len();
    out += &format!("no system signal: slow {}%\n", none);
    out += "\n[AVERAGES] slow vs smooth\n";
    for i in 0..n {
      out += &format!("{}: {} vs {}\n", names[i], num(mean(&bad, i)), num(mean(&good, i)));
    }
  }
  let found: Vec<&str> = (0..fnCount).filter(|&i| s.fnd.on[i]).map(|i| findingNames[i]).collect();
  if !found.is_empty() {
    out += &format!("analyzer findings: {}\n", found.join(", "));
  }
  let mut eps: Vec<(i64, i64, u8, [f64; n])> = Vec::new();
  for p in &bad {
    let m = signals(c, &p.1);
    match eps.last_mut() {
      Some(e) if p.0 - e.1 <= 4 && e.2 == m => {
        e.1 = p.0;
        for i in 0..n {
          let low = matches!(i, 0 | 10 | 11 | 13 | 16 | 17);
          e.3[i] = if low { e.3[i].min(p.1[i]) } else { e.3[i].max(p.1[i]) };
        }
      }
      _ => eps.push((p.0, p.0, m, p.1)),
    }
  }
  let total = eps.len();
  eps.sort_by(|a, b| b.3[1].total_cmp(&a.3[1]));
  eps.truncate(maxEpisodes);
  eps.sort_by_key(|e| e.0);
  out += &format!("\n[DROPS] {} episodes, {} listed (worst first kept, shown in time order)\n", total, eps.len());
  for (a, b, m, x) in &eps {
    out += &format!("{}-{} fps {}, worst {} ms: {}\n  {}\n", clock(*a), clock(*b), num(x[0]), num(x[1]), causeText(*m), row(x, 2));
  }
  out += "\n[PER MINUTE] averages\n";
  let mut i = 0;
  while i < r.data.len() {
    let min = r.data[i].0 / 60;
    let set: Vec<&Sample> = r.data[i..].iter().take_while(|p| p.0 / 60 == min).collect();
    let mut x = [f64::NAN; n];
    for k in 0..n {
      x[k] = mean(&set, k);
    }
    out += &format!("min {}: {}\n", min, row(&x, 0));
    i += set.len();
  }
  if !s.last.hot.is_empty() {
    out += "\n[BUSIEST THREADS] last analysis window\n";
    for h in &s.last.hot {
      out += &format!("{}: cpu {}%, wait {} us, on big cores {}%\n", h.comm, num(h.cpuPct), num(h.waitUs), num(h.bigShare * 100.0));
    }
    for b in &s.last.bg {
      out += &format!("background {}: cpu {}%\n", b.comm, num(b.cpuPct));
    }
  }
  out += "\n[TWEAKS]\n";
  for e in c.eng.e.iter().filter(|e| e.active) {
    let now = fsRead(&e.path, 64).map(|v| v.trim().to_string()).filter(|v| *v != e.applied && !e.blind);
    let drift = now.map(|v| format!(" (now {})", v)).unwrap_or_default();
    out += &format!("{} = {}{}\n", e.path, e.applied, drift);
  }
  for k in (0..gCount).filter(|&k| !c.supported[k]) {
    out += &format!("unsupported {}: {}\n", groupNames[k], c.why[k]);
  }
  events(c, &mut out);
  fsWriteAtomic(&path(c), &out, false);
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn dropsGetCauses() {
    let mut c = Ctx::default();
    c.plan = crate::config::PlanCfg::defaults();
    c.dataDir = std::env::temp_dir().to_string_lossy().into_owned();
    c.report.start = 1;
    let mut x = [f64::NAN; n];
    (x[0], x[1], x[3], x[10]) = (60.0, 20.0, 1.0, 100.0);
    c.report.data.push((2, x));
    (x[0], x[1], x[3]) = (8.0, 1400.0, 14.0);
    c.report.data.push((4, x));
    c.report.data.push((6, x));
    write(&mut c, &Session::default(), "running");
    let out = std::fs::read_to_string(path(&c)).unwrap();
    assert!(out.contains("memory shortage: slow 100%, smooth 0%"));
    assert!(out.contains("1 episodes"));
    println!("{}", out);
  }
}
