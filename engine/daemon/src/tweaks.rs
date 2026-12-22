// tweaks.rs
//
// By Jv3xz0

use crate::analysis::*;
use crate::config::Profile;
use crate::cpu::cpuTopKhz;
use crate::engine::{engReadVal, Wr};
use crate::soc::{socPlan, socThermal};
use crate::sysmon::memInfoRead;
use crate::util::*;
use crate::Ctx;

pub const maxWrites: usize = 192;

struct Plan {
  o: Vec<Wr>,
  why: String,
  probe: bool,
  err: i32,
}

impl Plan {
  fn writable(&mut self, p: &str) -> bool {
    match fsCanWrite(p) {
      Ok(()) => {
        self.err = 0;
        true
      }
      Err(c) => {
        self.err = c;
        false
      }
    }
  }

  fn setWhy(&mut self, s: String) {
    if self.why.is_empty() {
      self.why = clip(&s, 95).to_string();
    }
  }

  fn add(&mut self, path: &str, val: String) {
    if self.o.len() < maxWrites {
      self.o.push(Wr { path: path.to_string(), val, restore: String::new() });
    }
  }

  fn num(&mut self, path: &str, v: f64) {
    self.add(path, format!("{:.0}", v));
  }
}

fn pickFreq(fr: &[i64], want: f64, cap: f64, curMin: i64, curMax: i64, probe: bool) -> Option<i64> {
  let f = fr.iter().copied().find(|&f| f as f64 >= want && f as f64 <= cap && (probe || f <= curMax))?;
  (probe || f > curMin).then_some(f)
}

fn planCpuFloor(c: &Ctx, pr: &Profile, mask: u32, o: &mut Plan) {
  for (i, p) in c.topo.pol.iter().enumerate() {
    if mask & (1 << i) == 0 {
      continue;
    }
    if p.freqs.is_empty() && pr.cpuFloorPct < 100.0 {
      o.setWhy(format!("policy{} has no frequency table", p.id));
      continue;
    }
    let path = format!("{}/scaling_min_freq", p.dir);
    let pmax = format!("{}/scaling_max_freq", p.dir);
    if !o.writable(&path) {
      o.setWhy(format!("policy{} scaling_min_freq not writable ({})", p.id, errText(o.err)));
      continue;
    }
    let (Some(cmin), Some(cmax)) = (fsReadNum(&path), fsReadNum(&pmax)) else {
      o.setWhy(format!("policy{} limits unreadable", p.id));
      continue;
    };
    let top = cpuTopKhz(p) as f64;
    if pr.cpuFloorPct >= 100.0 {
      let had = o.o.len();
      if o.probe || cmax < top {
        o.num(&pmax, top);
      }
      if o.probe || cmin < top {
        o.num(&path, top);
      }
      if o.o.len() == had {
        o.setWhy(format!("policy{} already pinned at max", p.id));
      }
      continue;
    }
    let want = pr.cpuFloorPct / 100.0 * top;
    let cap = pr.cpuCapPct / 100.0 * top;
    match pickFreq(&p.freqs, want, cap, cmin as i64, cmax as i64, o.probe) {
      Some(f) => o.num(&path, f as f64),
      None => o.setWhy(format!("policy{} floor already at or above target", p.id)),
    }
  }
  if o.o.is_empty() {
    o.setWhy("no cpufreq policy usable".into());
  }
}

fn planCpuRate(c: &Ctx, pr: &Profile, mask: u32, o: &mut Plan) {
  for (i, p) in c.topo.pol.iter().enumerate() {
    if mask & (1 << i) == 0 {
      continue;
    }
    if p.rateFile.is_empty() {
      if p.governor == "performance" {
        o.setWhy(format!("not needed: policy{} governor performance already holds maximum clocks, rate limit exists only on schedutil", p.id));
      } else {
        o.setWhy(format!("policy{} governor {} has no rate limit tunable ({})", p.id, p.governor, p.rateNote));
      }
      continue;
    }
    let path = format!("{}/{}", p.rateDir, p.rateFile);
    let cur = if o.writable(&path) { fsReadNum(&path) } else { None };
    let Some(cur) = cur else {
      o.setWhy(format!("policy{} rate limit not accessible", p.id));
      continue;
    };
    if !o.probe && (cur <= pr.cpuRateUs || pr.cpuRateUs < 100.0) {
      o.setWhy("rate limit already low".into());
      continue;
    }
    o.num(&path, pr.cpuRateUs);
  }
  if o.o.is_empty() {
    o.setWhy("no schedutil rate limit tunable".into());
  }
}

fn planUclamp(pr: &Profile, o: &mut Plan) {
  let paths = ["/dev/cpuctl/top-app/cpu.uclamp.min", "/sys/fs/cgroup/top-app/cpu.uclamp.min", "/dev/cpuctl/cpu.uclamp.min"];
  let path = fsFindFirst(&paths).unwrap_or_else(|| paths[0].to_string());
  let t = pr.uclampPct;
  if !fsExists(&path) {
    return o.setWhy("cpu.uclamp.min not present (kernel without uclamp cgroup)".into());
  }
  if !o.writable(&path) {
    return o.setWhy(format!("cpu.uclamp.min not writable ({})", errText(o.err)));
  }
  let Some(raw) = fsRead(&path, 48) else { return o.setWhy("cpu.uclamp.min unreadable".into()) };
  let cur = if raw == "max" { 100.0 } else { atof(&raw) };
  if !(0.0..=100.0).contains(&t) {
    return o.setWhy("uclamp target out of range".into());
  }
  if !o.probe && cur >= t - 0.5 {
    return o.setWhy("uclamp already at or above target".into());
  }
  o.add(&path, format!("{:.2}", t));
}

fn planGed(o: &mut Plan) {
  let Some(dir) = fsList("/sys/kernel", 64)
    .into_iter()
    .map(|n| format!("/sys/kernel/{}/hal", n))
    .find(|d| fsExists(&format!("{}/custom_boost_gpu_freq", d)))
  else {
    return;
  };
  if !fsReadNum(&format!("{}/total_gpu_freq_level_count", dir)).map(|l| l >= 1.0).unwrap_or(false) {
    return;
  }
  for node in ["custom_boost_gpu_freq", "custom_upbound_gpu_freq"] {
    let path = format!("{}/{}", dir, node);
    if !o.writable(&path) {
      continue;
    }
    let Some(raw) = engReadVal(&path) else { continue };
    if !o.probe && atof(&raw) <= 0.0 {
      continue;
    }
    o.num(&path, 0.0);
  }
}

fn planGpuFloor(c: &Ctx, pr: &Profile, o: &mut Plan) {
  let g = &c.gpu;
  if !g.ok {
    return o.setWhy("no GPU devfreq node".into());
  }
  let Some(&last) = g.freqs.last() else { return o.setWhy("GPU has no available_frequencies table".into()) };
  let top = last as f64;
  let path = format!("{}/min_freq", g.dir);
  let pmax = format!("{}/max_freq", g.dir);
  if !o.writable(&path) {
    return o.setWhy(format!("GPU min_freq not writable ({})", errText(o.err)));
  }
  let (Some(cmin), Some(cmax)) = (fsReadNum(&path), fsReadNum(&pmax)) else { return o.setWhy("GPU limits unreadable".into()) };
  if pr.gpuFloorPct >= 100.0 {
    let gov = format!("{}/governor", g.dir);
    let govs = fsRead(&format!("{}/available_governors", g.dir), 160).unwrap_or_default();
    if hasText(&govs, "performance") && o.writable(&gov) {
      if let Some(cur) = engReadVal(&gov) {
        if o.probe || cur != "performance" {
          o.add(&gov, "performance".to_string());
        }
      }
    }
    if (o.probe || cmax < top) && o.writable(&pmax) {
      o.num(&pmax, top);
    }
    if o.probe || cmin < top {
      o.num(&path, top);
    }
    planGed(o);
    if o.o.is_empty() {
      o.setWhy("GPU already pinned at max".into());
    }
    return;
  }
  match pickFreq(&g.freqs, pr.gpuFloorPct / 100.0 * top, pr.gpuCapPct / 100.0 * top, cmin as i64, cmax as i64, o.probe) {
    Some(f) => o.num(&path, f as f64),
    None => o.setWhy("GPU floor already at or above target".into()),
  }
}

fn planVm(path: &str, target: f64, raise: bool, o: &mut Plan) {
  if !fsExists(path) {
    return o.setWhy(format!("{} missing", path));
  }
  let cur = if o.writable(path) { fsReadNum(path) } else { None };
  let Some(cur) = cur else { return o.setWhy(format!("{} not accessible", path)) };
  let done = if raise { cur >= target } else { cur <= target };
  if !o.probe && done {
    return o.setWhy(format!("{} already at target", path));
  }
  o.num(path, target);
}

fn planSwap(pr: &Profile, o: &mut Plan) {
  let m = memInfoRead();
  let mut target = pr.memSwappiness;
  if !m.ok || m.swapTotalKb <= 0 {
    return o.setWhy("no swap or zram configured".into());
  }
  if m.totalKb <= 4608 * 1024 && target > 40.0 {
    target = 40.0;
  }
  planVm("/proc/sys/vm/swappiness", target, false, o);
}

fn raPath(dev: &str, o: &mut Plan) -> Option<String> {
  let base = format!("/sys/block/{}/queue/read_ahead_kb", dev);
  if o.writable(&base) {
    return Some(base);
  }
  let devNum = fsRead(&format!("/sys/block/{}/dev", dev), 24)?;
  let alt = format!("/sys/class/bdi/{}/read_ahead_kb", devNum);
  o.writable(&alt).then_some(alt)
}

fn planReadAhead(c: &Ctx, pr: &Profile, o: &mut Plan) {
  for name in &c.blk.name {
    let Some(path) = raPath(name, o) else {
      o.setWhy(format!("{} read_ahead_kb not writable ({})", name, errText(o.err)));
      continue;
    };
    let Some(cur) = fsReadNum(&path) else {
      o.setWhy(format!("{} read_ahead_kb unreadable", name));
      continue;
    };
    if o.probe || cur != pr.ioReadAheadKb {
      o.num(&path, pr.ioReadAheadKb);
    }
  }
  if c.blk.name.is_empty() {
    o.setWhy("no block devices found".into());
  }
  if o.o.is_empty() {
    o.setWhy("read-ahead already at target".into());
  }
}

fn planIoSched(c: &Ctx, pr: &Profile, o: &mut Plan) {
  for name in &c.blk.name {
    let path = format!("/sys/block/{}/queue/scheduler", name);
    if !o.writable(&path) {
      continue;
    }
    let (Some(raw), Some(cur)) = (fsRead(&path, 160), engReadVal(&path)) else { continue };
    let listed = raw.split(' ').any(|t| t.trim_start_matches('[').trim_end_matches(']') == pr.ioSched);
    if !listed || pr.ioSched.is_empty() || (!o.probe && cur == pr.ioSched) {
      continue;
    }
    o.add(&path, pr.ioSched.clone());
  }
  if o.o.is_empty() {
    o.setWhy("preferred I/O scheduler unavailable or already active".into());
  }
}

fn plan(c: &Ctx, g: usize, pr: &Profile, mask: u32, probe: bool) -> (Vec<Wr>, String) {
  let mut o = Plan { o: Vec::new(), why: String::new(), probe, err: 0 };
  match g {
    gCpuFloor => planCpuFloor(c, pr, mask, &mut o),
    gCpuRate => planCpuRate(c, pr, mask, &mut o),
    gTopUclamp => planUclamp(pr, &mut o),
    gGpuFloor => planGpuFloor(c, pr, &mut o),
    gMemReclaim => {
      planVm("/proc/sys/vm/watermark_scale_factor", pr.memWatermark, true, &mut o);
      if o.o.is_empty() {
        o.setWhy("memory reclaim already at target".into());
      }
    }
    gMemSwap => planSwap(pr, &mut o),
    gIoReadAhead => planReadAhead(c, pr, &mut o),
    gIoSched => planIoSched(c, pr, &mut o),
    gSoc => {
      o.o = socPlan(c, if pr.name == "performance" { 2 } else { 1 });
      if o.o.is_empty() {
        o.setWhy("no SoC control found".into());
      }
    }
    gThermal => {
      o.o = socThermal(c);
      if o.o.is_empty() {
        o.setWhy("no supported thermal throttling control".into());
      }
    }
    _ => o.setWhy("unknown group".into()),
  }
  (o.o, o.why)
}

pub fn twPlan(c: &Ctx, group: usize, pr: &Profile, cluMask: u32) -> (Vec<Wr>, String) {
  plan(c, group, pr, cluMask, false)
}

pub fn twProbe(c: &mut Ctx) {
  for g in 0..gCount {
    let (w, why) = plan(c, g, &c.plan.prof[0], !0, true);
    c.supported[g] = !w.is_empty();
    if w.is_empty() {
      logSuccess!("tweak {} unavailable: {}", groupNames[g], if why.is_empty() { "no usable interface" } else { &why });
      c.why[g] = why;
    } else {
      c.why[g] = String::new();
    }
  }
}
