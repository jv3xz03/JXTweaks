// sysmon.rs
//
// By Jv3xz0

use crate::cpu::maxCpus;
use crate::util::*;

const maxBlk: usize = 12;
const maxIrq: usize = 512;
const maxFreqs: usize = 64;

fn hasAny(n: &str, list: &[&str]) -> bool {
  list.iter().any(|k| hasText(n, k))
}

const utilPaths: [&str; 6] = [
  "/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage",
  "/sys/class/kgsl/kgsl-3d0/devfreq/gpu_load",
  "/sys/kernel/gpu/gpu_busy",
  "/sys/kernel/ged/hal/gpu_utilization",
  "/proc/mali/utilization",
  "/sys/module/ged/parameters/gpu_loading",
];

#[derive(Default)]
pub struct Gpu {
  pub dir: String,
  pub utilPath: String,
  pub freqPath: String,
  pub name: String,
  pub maxHz: i64,
  pub freqs: Vec<i64>,
  pub ok: bool,
  pub live: bool,
  pub doubt: bool,
  pub generic: bool,
  pub freqScale: f64,
}

fn genericIn(g: &mut Gpu, dir: &str) -> bool {
  for f in ["gpu_busy_percentage", "gpu_busy_percent", "gpu_load", "utilization", "utilisation", "gpu_busy", "load"] {
    let path = format!("{}/{}", dir, f);
    if fsReadNum(&path).map(|x| (0.0..=100.0).contains(&x)).unwrap_or(false) {
      g.utilPath = path;
      g.generic = true;
      return true;
    }
  }
  false
}

fn genericScan(g: &mut Gpu) -> bool {
  let tags = ["gpu", "mali", "g3d"];
  let skip = ["bw", "bus", "ddr", "mem", "cache", "cpu", "llcc"];
  if !g.dir.is_empty() {
    let dir = g.dir.clone();
    if genericIn(g, &dir) || genericIn(g, &format!("{}/device", dir)) {
      return true;
    }
  }
  if genericIn(g, "/sys/class/misc/mali0/device") || genericIn(g, "/sys/kernel/gpu") {
    return true;
  }
  for root in ["/sys/devices/platform", "/sys/devices/platform/soc"] {
    for n in fsList(root, 256) {
      if hasAny(&n, &tags) && !hasAny(&n, &skip) && genericIn(g, &format!("{}/{}", root, n)) {
        return true;
      }
    }
  }
  fsFindTagged("/sys/class/kgsl", &["kgsl", "3d"], &[]).map(|d| genericIn(g, &d)).unwrap_or(false)
}

fn exposed(g: &Gpu) -> String {
  if g.dir.is_empty() {
    return "no GPU node found".to_string();
  }
  let mut out = String::new();
  for dir in [g.dir.clone(), format!("{}/device", g.dir)] {
    for n in fsList(&dir, 64) {
      if out.len() + 24 >= 200 || ["power", "subsystem", "uevent", "driver", "device"].contains(&n.as_str()) {
        continue;
      }
      if !out.is_empty() {
        out.push(' ');
      }
      out += &n;
    }
  }
  if out.is_empty() { "nothing readable".to_string() } else { out }
}

pub fn gpuDiscover() -> Gpu {
  let incl = ["kgsl", "mali", "gpu", "g3d", "pvr", "bifrost", "midgard"];
  let excl = ["bw", "bus", "ddr", "mem", "cache", "llcc", "cpu"];
  let mut g = Gpu::default();
  for n in fsList("/sys/class/devfreq", 128) {
    if !hasAny(&n, &incl) || hasAny(&n, &excl) {
      continue;
    }
    g.dir = format!("/sys/class/devfreq/{}", n);
    let Some(x) = fsReadNum(&format!("{}/max_freq", g.dir)).filter(|&v| v > 0.0) else { continue };
    g.maxHz = x as i64;
    if let Some(buf) = fsReadRaw(&format!("{}/available_frequencies", g.dir), 1024) {
      g.freqs = parseNums(&buf, maxFreqs).into_iter().map(|v| v as i64).collect();
      g.freqs.sort();
    }
    g.name = clip(&n, 47).to_string();
    g.ok = true;
    break;
  }
  if !g.ok {
    g.dir.clear();
    logError!("GPU devfreq node not found: GPU frequency control unavailable");
  }
  if let Some(p) = utilPaths.iter().find(|p| fsReadNum(p).is_some()) {
    g.utilPath = p.to_string();
  }
  if g.utilPath.is_empty() {
    genericScan(&mut g);
  }
  if g.utilPath.is_empty() {
    logSuccess!(
      "GPU load source not exposed by this kernel ({} exposes: {}): GPU-bound detection is skipped, GPU clock control and tweaks are unaffected",
      if g.dir.is_empty() { "GPU" } else { &g.name },
      exposed(&g)
    );
  }
  if g.ok {
    g.freqPath = format!("{}/cur_freq", g.dir);
    g.freqScale = 1.0;
  }
  if g.freqPath.is_empty() || fsReadNum(&g.freqPath).is_none() {
    let alts = [
      ("/sys/class/kgsl/kgsl-3d0/gpuclk", 1.0),
      ("/sys/kernel/ged/hal/current_freqency", 1000.0),
      ("/sys/kernel/gpu/gpu_clock", 1000000.0),
    ];
    if let Some((p, scale)) = alts.iter().find(|a| fsReadNum(a.0).is_some()) {
      g.freqPath = p.to_string();
      g.freqScale = *scale;
    }
  }
  g
}

fn clampPct(v: f64) -> f64 {
  if v < 0.0 { f64::NAN } else { v.min(100.0) }
}

pub fn gpuUtil(g: &mut Gpu) -> f64 {
  if g.doubt {
    return f64::NAN;
  }
  if g.live {
    return match fsReadNum(&g.utilPath) {
      Some(v) if !(g.generic && v > 100.0) => clampPct(v),
      _ => f64::NAN,
    };
  }
  if g.generic && !g.utilPath.is_empty() {
    return match fsReadNum(&g.utilPath) {
      Some(v) if v > 0.0 && v <= 100.0 => {
        g.live = true;
        v
      }
      _ => f64::NAN,
    };
  }
  for p in utilPaths {
    if let Some(v) = fsReadNum(p).filter(|&v| v > 0.0) {
      g.utilPath = p.to_string();
      g.live = true;
      return clampPct(v);
    }
  }
  f64::NAN
}

pub fn gpuCurHz(g: &Gpu) -> i64 {
  if g.freqPath.is_empty() {
    return -1;
  }
  fsReadNum(&g.freqPath).map(|v| (v * g.freqScale) as i64).unwrap_or(-1)
}

#[derive(Default, Clone, Copy)]
pub struct Psi {
  pub someUs: u64,
  pub fullUs: u64,
  pub ok: bool,
}

#[derive(Default, Clone, Copy)]
pub struct PsiSet {
  pub cpu: Psi,
  pub mem: Psi,
  pub io: Psi,
}

fn psiOne(path: &str) -> Psi {
  let Some(b) = fsReadRaw(path, 256).filter(|b| !b.is_empty()) else { return Psi::default() };
  let total = |kind: &str| {
    b.find(kind)
      .and_then(|l| b[l..].split_once("total="))
      .map(|(_, t)| atoi(t) as u64)
      .unwrap_or(0)
  };
  Psi { someUs: total("some"), fullUs: total("full"), ok: true }
}

pub fn psiRead() -> (PsiSet, bool) {
  let p = PsiSet { cpu: psiOne("/proc/pressure/cpu"), mem: psiOne("/proc/pressure/memory"), io: psiOne("/proc/pressure/io") };
  let any = p.cpu.ok || p.mem.ok || p.io.ok;
  (p, any)
}

#[derive(Default, Clone, Copy)]
pub struct VmStat {
  pub allocstall: u64,
  pub pgscanDirect: u64,
  pub pswpin: u64,
  pub pswpout: u64,
  pub refault: u64,
  pub majfault: u64,
  pub ok: bool,
}

pub fn vmRead() -> VmStat {
  let mut v = VmStat::default();
  let Some(buf) = fsReadRaw("/proc/vmstat", 65536) else { return v };
  for line in buf.lines() {
    let mut it = line.split_whitespace();
    let (Some(key), Some(val)) = (it.next(), it.next().and_then(|x| x.parse::<u64>().ok())) else { continue };
    if key.starts_with("allocstall") {
      v.allocstall += val;
    } else if key.starts_with("pgscan_direct") {
      v.pgscanDirect += val;
    } else if key == "pswpin" {
      v.pswpin = val;
    } else if key == "pswpout" {
      v.pswpout = val;
    } else if key.starts_with("workingset_refault") {
      v.refault += val;
    } else if key == "pgmajfault" {
      v.majfault = val;
    }
  }
  v.ok = true;
  v
}

#[derive(Default, Clone, Copy)]
pub struct MemInfo {
  pub availKb: i64,
  pub totalKb: i64,
  pub swapTotalKb: i64,
  pub swapFreeKb: i64,
  pub ok: bool,
}

pub fn memInfoRead() -> MemInfo {
  let mut m = MemInfo::default();
  let Some(buf) = fsReadRaw("/proc/meminfo", 16384) else { return m };
  for line in buf.lines() {
    let Some((key, val)) = line.split_once(':') else { continue };
    let val = atoi(val);
    match key {
      "MemAvailable" => m.availKb = val,
      "MemTotal" => m.totalKb = val,
      "SwapTotal" => m.swapTotalKb = val,
      "SwapFree" => m.swapFreeKb = val,
      _ => {}
    }
  }
  m.ok = m.totalKb > 0;
  m
}

pub fn zramRatio() -> Option<f64> {
  let b = fsReadRaw("/sys/block/zram0/mm_stat", 256)?;
  let v: Vec<u64> = b.split_whitespace().map_while(|x| x.parse().ok()).collect();
  if v.len() < 3 {
    return None;
  }
  Some(if v[1] > 0 { v[0] as f64 / v[1] as f64 } else { 0.0 })
}

#[derive(Default)]
pub struct Blk {
  pub name: Vec<String>,
  pub primary: usize,
}

fn diskName(n: &str) -> bool {
  !["loop", "ram", "zram", "dm-", "nbd", "sr", "md"].iter().any(|k| n.starts_with(k))
    && !hasText(n, "boot")
    && !hasText(n, "rpmb")
    && ["sd", "mmcblk", "nvme", "vd"].iter().any(|k| n.starts_with(k))
}

pub fn ioDiscover() -> Blk {
  let mut b = Blk::default();
  let mut best = -1.0;
  for n in fsList("/sys/block", 512) {
    if b.name.len() >= maxBlk {
      break;
    }
    if !diskName(&n) || !fsExists(&format!("/sys/block/{}/queue/read_ahead_kb", n)) {
      continue;
    }
    if fsReadNum(&format!("/sys/block/{}/removable", n)).map(|r| r > 0.0).unwrap_or(false) {
      continue;
    }
    if let Some(sz) = fsReadNum(&format!("/sys/block/{}/size", n)).filter(|&s| s > best) {
      best = sz;
      b.primary = b.name.len();
    }
    b.name.push(n);
  }
  if b.name.is_empty() {
    logError!("block devices not found: storage analysis and I/O tweaks unavailable");
  }
  b
}

#[derive(Default, Clone, Copy)]
pub struct BlkStat {
  pub rIos: u64,
  pub rTicks: u64,
  pub wIos: u64,
  pub wTicks: u64,
  pub ioTicks: u64,
  pub ok: bool,
}

pub fn ioRead(dev: &str) -> BlkStat {
  if fsReadNum(&format!("/sys/block/{}/queue/iostats", dev)) == Some(0.0) {
    return BlkStat::default();
  }
  let buf = fsReadRaw(&format!("/sys/block/{}/stat", dev), 256).unwrap_or_default();
  let v: Vec<u64> = buf.split_whitespace().map_while(|x| x.parse().ok()).collect();
  if v.len() < 10 {
    return BlkStat::default();
  }
  BlkStat { rIos: v[0], rTicks: v[3], wIos: v[4], wTicks: v[7], ioTicks: v[9], ok: true }
}

#[derive(Default)]
pub struct IrqSnap {
  pub cpu: Vec<u64>,
  pub tot: Vec<u64>,
  pub names: Vec<String>,
  pub ok: bool,
}

pub fn irqRead() -> IrqSnap {
  let mut s = IrqSnap::default();
  let Some(buf) = fsReadRaw("/proc/interrupts", 262144) else { return s };
  let mut lines = buf.lines();
  let nCpu = lines.next().map(|l| l.matches("CPU").count()).unwrap_or(0).min(maxCpus);
  s.cpu = vec![0; nCpu];
  for line in lines {
    if s.tot.len() >= maxIrq {
      break;
    }
    let line = trimEnd(line);
    let Some((_, mut rest)) = line.split_once(':') else { continue };
    let mut sum = 0u64;
    for c in 0..nCpu {
      let t = rest.trim_start();
      let end = t.find(|ch: char| !ch.is_ascii_digit()).unwrap_or(t.len());
      let Ok(v) = t[..end].parse::<u64>() else { break };
      s.cpu[c] += v;
      sum += v;
      rest = &t[end..];
    }
    let rest = rest.trim_start_matches(' ');
    let name = if line.find("IPI").map(|i| i < line.len() - rest.len()).unwrap_or(true) {
      rest.rsplit(' ').next().unwrap_or("")
    } else {
      rest
    };
    s.names.push(if name.is_empty() { "irq".to_string() } else { clip(name, 31).to_string() });
    s.tot.push(sum);
  }
  s.ok = nCpu > 0;
  s
}

#[derive(Default)]
pub struct Thermal {
  cpu: Vec<String>,
  gpu: Vec<String>,
  pub bat: String,
  batCap: String,
  batStatus: String,
  zones: String,
  pub cpuShared: bool,
  pub gpuShared: bool,
}

fn normTemp(raw: f64) -> f64 {
  let a = raw.abs();
  if a >= 10000.0 {
    raw / 1000.0
  } else if a >= 150.0 {
    raw / 10.0
  } else {
    raw
  }
}

fn tokenIs(kind: &str, tok: &str) -> bool {
  kind.split(|c: char| !c.is_ascii_alphanumeric()).any(|t| t.eq_ignore_ascii_case(tok))
}

fn maxZone(list: &[String]) -> f64 {
  list
    .iter()
    .filter_map(|p| fsReadNum(p))
    .map(normTemp)
    .filter(|&v| v > -40.0 && v < 200.0)
    .fold(f64::NAN, f64::max)
}

impl Thermal {
  pub fn hasCpu(&self) -> bool {
    !self.cpu.is_empty()
  }

  pub fn hasGpu(&self) -> bool {
    !self.gpu.is_empty()
  }

  pub fn cpuTemp(&self) -> f64 {
    maxZone(&self.cpu)
  }

  pub fn gpuTemp(&self) -> f64 {
    maxZone(&self.gpu)
  }

  pub fn batTemp(&self) -> f64 {
    if self.bat.is_empty() {
      return f64::NAN;
    }
    let v = fsReadNum(&self.bat).map(normTemp).unwrap_or(f64::NAN);
    if v > -40.0 && v < 200.0 { v } else { f64::NAN }
  }

  pub fn batLevel(&self) -> i64 {
    if self.batCap.is_empty() {
      return -1;
    }
    fsReadNum(&self.batCap).map(|v| v as i64).unwrap_or(-1)
  }

  pub fn batStatus(&self) -> String {
    if self.batStatus.is_empty() {
      return String::new();
    }
    fsRead(&self.batStatus, 32).unwrap_or_default()
  }
}

pub fn thermDiscover() -> Thermal {
  let mut t = Thermal::default();
  let mut socPath = String::new();
  let mut root = "/sys/class/thermal";
  let mut names = fsList(root, 512);
  if names.is_empty() {
    root = "/sys/devices/virtual/thermal";
    names = fsList(root, 512);
  }
  for n in names.iter().filter(|n| n.starts_with("thermal_zone")) {
    let Some(kind) = fsRead(&format!("{}/{}/type", root, n), 48) else { continue };
    let path = format!("{}/{}/temp", root, n);
    if t.zones.len() + kind.len() + 3 < 200 {
      if !t.zones.is_empty() {
        t.zones += ", ";
      }
      t.zones += &kind;
    }
    if hasAny(&kind, &["gpu", "mali", "g3d", "pvr"]) {
      if t.gpu.len() < 3 {
        t.gpu.push(path);
      }
    } else if hasAny(&kind, &["cpu", "big", "little", "cluster", "prime"]) {
      if t.cpu.len() < 6 {
        t.cpu.push(path);
      }
    } else if (hasAny(&kind, &["soc", "mtktsap", "tsap"]) || tokenIs(&kind, "ap")) && socPath.is_empty() {
      socPath = path;
    } else if hasText(&kind, "battery") && t.bat.is_empty() {
      t.bat = path;
    }
  }
  if t.cpu.is_empty() && !socPath.is_empty() {
    t.cpu.push(socPath.clone());
    t.cpuShared = true;
  }
  if t.gpu.is_empty() && !socPath.is_empty() {
    t.gpu.push(socPath);
    t.gpuShared = true;
  }
  let fill = |slot: &mut String, p: String| {
    if slot.is_empty() && fsExists(&p) {
      *slot = p;
    }
  };
  let mut supplies: Vec<String> = fsList("/sys/class/power_supply", 128)
    .into_iter()
    .filter(|n| hasText(n, "battery") || hasText(n, "bms") || n.starts_with("bat"))
    .collect();
  supplies.push("battery".to_string());
  for s in supplies {
    let dir = format!("/sys/class/power_supply/{}", s);
    fill(&mut t.bat, format!("{}/temp", dir));
    fill(&mut t.batCap, format!("{}/capacity", dir));
    fill(&mut t.batStatus, format!("{}/status", dir));
  }
  let zones = if t.zones.is_empty() { "none" } else { &t.zones };
  if t.cpu.is_empty() {
    logError!("CPU thermal zones not found: CPU temperature unavailable (zones: {})", zones);
  } else if t.cpuShared {
    logSuccess!("CPU thermal zone not found: using the SoC sensor for CPU temperature");
  }
  if t.gpu.is_empty() {
    logError!("GPU thermal zones not found: GPU temperature unavailable (zones: {})", zones);
  } else if t.gpuShared {
    logSuccess!("GPU thermal zone not found: using the SoC sensor for GPU temperature");
  }
  if t.bat.is_empty() {
    logError!("battery temperature source not found: battery temperature unavailable");
  }
  t
}
