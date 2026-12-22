// config.rs
//
// By Jv3xz0

use crate::analysis::{gCount, groupNames, maxCand};
use crate::util::*;

pub const maxGames: usize = 128;
pub const pkgLen: usize = 96;

pub fn pkgValid(p: &str) -> bool {
  let b = p.as_bytes();
  b.len() >= 3
    && b.len() < pkgLen
    && b[0].is_ascii_alphabetic()
    && b.iter().all(|&c| c == b'.' || c == b'_' || c.is_ascii_alphanumeric())
    && b.contains(&b'.')
}

fn profileValid(n: &str) -> bool {
  n == "balanced" || n == "performance"
}

pub fn downscaleValid(h: i64) -> bool {
  h == 0 || ((10..=100).contains(&h) && h % 10 == 0)
}

pub fn refreshValid(hz: i64) -> bool {
  hz == 0 || (24..=240).contains(&hz)
}

#[derive(Clone, Default)]
pub struct Game {
  pub pkg: String,
  pub tweaks: bool,
  pub dnd: bool,
  pub profile: String,
  pub thermal: bool,
  pub downscale: i64,
  pub refresh: i64,
}

impl Game {
  pub fn wanted(&self) -> bool {
    self.tweaks || self.dnd || self.thermal
  }
}

#[derive(Default)]
pub struct Games {
  pub g: Vec<Game>,
  pub file: String,
}

fn parseGame(line: &str) -> Option<Game> {
  let mut it = line.split_whitespace();
  let pkg = it.next()?;
  let int = |s: &str| {
    let (v, n) = strtoll(s);
    (n > 0).then_some(v)
  };
  let t = int(it.next()?)?;
  let d = int(it.next()?)?;
  if !pkgValid(pkg) {
    return None;
  }
  let mut prof = it.next().unwrap_or("balanced");
  if prof == "max" {
    prof = "performance";
  }
  if !profileValid(prof) {
    prof = "balanced";
  }
  let mut rest = it.map_while(int);
  let th = rest.next().unwrap_or(0);
  let ds = rest.next().unwrap_or(0);
  let rr = rest.next().unwrap_or(0);
  Some(Game {
    pkg: pkg.to_string(),
    tweaks: t != 0,
    dnd: d != 0,
    profile: prof.to_string(),
    thermal: th != 0,
    downscale: if downscaleValid(ds) { ds } else { 0 },
    refresh: if refreshValid(rr) { rr } else { 0 },
  })
}

impl Games {
  pub fn load(file: &str) -> Games {
    let buf = readReal(file, maxGames * 160).unwrap_or_default();
    let g = buf.lines().filter_map(parseGame).take(maxGames).collect();
    Games { g, file: file.to_string() }
  }

  pub fn save(&self) -> bool {
    let mut buf = String::new();
    for e in &self.g {
      buf += &format!("{} {} {} {}", e.pkg, e.tweaks as i32, e.dnd as i32, e.profile);
      if e.refresh != 0 {
        buf += &format!(" {} {} {}", e.thermal as i32, e.downscale, e.refresh);
      } else if e.downscale != 0 {
        buf += &format!(" {} {}", e.thermal as i32, e.downscale);
      } else if e.thermal {
        buf += " 1";
      }
      buf.push('\n');
    }
    fsWriteAtomic(&self.file, &buf, true)
  }

  pub fn find(&self, pkg: &str) -> Option<&Game> {
    self.g.iter().find(|e| e.pkg == pkg)
  }

  fn index(&self, pkg: &str) -> Option<usize> {
    self.g.iter().position(|e| e.pkg == pkg)
  }

  fn add(&mut self, pkg: &str) -> Option<usize> {
    if self.g.len() >= maxGames {
      return None;
    }
    self.g.push(Game { pkg: pkg.to_string(), profile: "balanced".to_string(), ..Game::default() });
    Some(self.g.len() - 1)
  }

  pub fn set(&mut self, pkg: &str, tweaks: bool, dnd: bool, profile: &str, thermal: bool) -> bool {
    let at = self.index(pkg);
    if !pkgValid(pkg) {
      return false;
    }
    let profile = match profile {
      "" => "balanced",
      "max" => "performance",
      p => p,
    };
    if !profileValid(profile) {
      return false;
    }
    let extra = at.map(|i| self.g[i].downscale != 0 || self.g[i].refresh != 0).unwrap_or(false);
    if !tweaks && !dnd && !thermal && !extra {
      if let Some(i) = at {
        self.g.swap_remove(i);
      }
      return self.save();
    }
    let Some(i) = at.or_else(|| self.add(pkg)) else { return false };
    let e = &mut self.g[i];
    e.tweaks = tweaks;
    e.dnd = dnd;
    e.thermal = thermal;
    e.profile = profile.to_string();
    self.save()
  }

  fn setExtra(&mut self, pkg: &str, v: i64, apply: fn(&mut Game, i64)) -> bool {
    let at = match self.index(pkg) {
      Some(i) => i,
      None if v == 0 => return true,
      None => match self.add(pkg) {
        Some(i) => i,
        None => return false,
      },
    };
    apply(&mut self.g[at], v);
    let e = &self.g[at];
    if v == 0 && !e.wanted() && e.downscale == 0 && e.refresh == 0 {
      self.g.swap_remove(at);
    }
    self.save()
  }

  pub fn setDownscale(&mut self, pkg: &str, h: i64) -> bool {
    pkgValid(pkg) && downscaleValid(h) && self.setExtra(pkg, h, |e, v| e.downscale = v)
  }

  pub fn setRefresh(&mut self, pkg: &str, hz: i64) -> bool {
    pkgValid(pkg) && refreshValid(hz) && self.setExtra(pkg, hz, |e, v| e.refresh = v)
  }
}

#[derive(Default, Clone)]
pub struct Thresholds {
  pub dvfsUtilPct: f64,
  pub dvfsFreqPct: f64,
  pub placementHotPct: f64,
  pub placementBigShare: f64,
  pub schedWaitUs: f64,
  pub gpuBusyPct: f64,
  pub gpuLagFreqPct: f64,
  pub gpuSatFreqPct: f64,
  pub memPsiPct: f64,
  pub memFullPct: f64,
  pub allocstallPerSec: f64,
  pub swapPagesPerSec: f64,
  pub ioPsiPct: f64,
  pub ioAwaitMs: f64,
  pub irqSkew: f64,
  pub targetFps: f64,
  pub targetJankPct: f64,
}

#[derive(Default, Clone)]
pub struct Profile {
  pub name: String,
  pub ioSched: String,
  pub cpuFloorPct: f64,
  pub cpuCapPct: f64,
  pub cpuRateUs: f64,
  pub uclampPct: f64,
  pub gpuFloorPct: f64,
  pub gpuCapPct: f64,
  pub memWatermark: f64,
  pub memSwappiness: f64,
  pub ioReadAheadKb: f64,
}

#[derive(Default, Clone)]
pub struct PlanCfg {
  pub loaded: bool,
  pub unverified: bool,
  pub adaptive: bool,
  pub cleanup: bool,
  pub timeline: bool,
  pub priority: bool,
  pub enabled: [bool; gCount],
  pub warmupSec: i64,
  pub windowSec: i64,
  pub settleSec: i64,
  pub maxBaselineSec: i64,
  pub sampleMs: i64,
  pub idleMs: i64,
  pub maxTrials: i64,
  pub minFrames: i64,
  pub firstSampleSec: i64,
  pub remeasureSec: i64,
  pub exitVerifySec: i64,
  pub exitChecks: i64,
  pub limCpuC: f64,
  pub limGpuC: f64,
  pub limBatC: f64,
  pub softMarginC: f64,
  pub th: Thresholds,
  pub prof: [Profile; 2],
  pub family: String,
}

fn profileDefaults(name: &str, level: usize) -> Profile {
  let pick = |a: f64, b: f64| if level == 0 { a } else { b };
  Profile {
    name: name.to_string(),
    ioSched: "mq-deadline".to_string(),
    cpuFloorPct: pick(60.0, 100.0),
    cpuCapPct: pick(80.0, 100.0),
    cpuRateUs: 500.0,
    uclampPct: pick(40.0, 100.0),
    gpuFloorPct: pick(60.0, 100.0),
    gpuCapPct: pick(80.0, 100.0),
    memWatermark: 40.0,
    memSwappiness: 60.0,
    ioReadAheadKb: 32.0,
  }
}

impl PlanCfg {
  pub fn defaults() -> PlanCfg {
    PlanCfg {
      warmupSec: 4,
      windowSec: 8,
      settleSec: 2,
      maxBaselineSec: 40,
      sampleMs: 800,
      idleMs: 2000,
      maxTrials: 4,
      minFrames: 150,
      firstSampleSec: 90,
      exitVerifySec: 30,
      exitChecks: 5,
      limCpuC: 90.0,
      limGpuC: 90.0,
      limBatC: 44.0,
      softMarginC: 4.0,
      th: Thresholds {
        dvfsUtilPct: 70.0,
        dvfsFreqPct: 65.0,
        placementHotPct: 60.0,
        placementBigShare: 0.5,
        schedWaitUs: 2000.0,
        gpuBusyPct: 85.0,
        gpuLagFreqPct: 80.0,
        gpuSatFreqPct: 95.0,
        memPsiPct: 5.0,
        memFullPct: 1.0,
        allocstallPerSec: 20.0,
        swapPagesPerSec: 2000.0,
        ioPsiPct: 5.0,
        ioAwaitMs: 15.0,
        irqSkew: 3.0,
        targetFps: 60.0,
        targetJankPct: 2.0,
      },
      prof: [profileDefaults("balanced", 0), profileDefaults("performance", 1)],
      ..PlanCfg::default()
    }
  }

  pub fn profile(&self, name: &str) -> &Profile {
    &self.prof[(name == "performance") as usize]
  }

  fn setKey(&mut self, k: &str, v: &str) {
    let (d, used) = strtod(v);
    let on = atoi(v) != 0;
    if let Some(name) = k.strip_prefix("tweak.") {
      if let Some(g) = groupNames.iter().position(|n| *n == name) {
        self.enabled[g] = on;
      }
      return;
    }
    match k {
      "priority" => self.priority = on,
      "timeline" => self.timeline = on,
      "cleanup" => self.cleanup = on,
      "adaptive" => self.adaptive = on,
      "family" => self.family = clip(v, 15).to_string(),
      _ => {}
    }
    if let Some(rest) = k.strip_prefix("profile.") {
      let Some((name, field)) = rest.split_once('.') else { return };
      let i = match name {
        "balanced" => 0,
        "performance" => 1,
        _ => return,
      };
      let pr = &mut self.prof[i];
      if field == "ioSched" {
        pr.ioSched = clip(v, 15).to_string();
        return;
      }
      if used == 0 {
        return;
      }
      match field {
        "cpuFloorPct" => pr.cpuFloorPct = d,
        "cpuCapPct" => pr.cpuCapPct = d,
        "cpuRateUs" => pr.cpuRateUs = d,
        "uclampPct" => pr.uclampPct = d,
        "gpuFloorPct" => pr.gpuFloorPct = d,
        "gpuCapPct" => pr.gpuCapPct = d,
        "memWatermark" => pr.memWatermark = d,
        "memSwappiness" => pr.memSwappiness = d,
        "ioReadAheadKb" => pr.ioReadAheadKb = d,
        _ => {}
      }
      return;
    }
    if used == 0 {
      return;
    }
    let n = d as i64;
    let th = &mut self.th;
    match k {
      "limit.cpuC" => self.limCpuC = d,
      "limit.gpuC" => self.limGpuC = d,
      "limit.batteryC" => self.limBatC = d,
      "limit.softMarginC" => self.softMarginC = d,
      "timing.warmupSec" => self.warmupSec = n,
      "timing.windowSec" => self.windowSec = n,
      "timing.settleSec" => self.settleSec = n,
      "timing.maxBaselineSec" => self.maxBaselineSec = n,
      "timing.sampleMs" => self.sampleMs = n,
      "timing.idleMs" => self.idleMs = n,
      "timing.maxTrials" => self.maxTrials = n,
      "timing.firstSampleSec" => self.firstSampleSec = n,
      "timing.remeasureSec" => self.remeasureSec = n,
      "timing.exitVerifySec" => self.exitVerifySec = n,
      "timing.exitChecks" => self.exitChecks = n,
      "verify.minFrames" => self.minFrames = n,
      "verify.allowUnverified" => self.unverified = n != 0,
      "detect.dvfsUtilPct" => th.dvfsUtilPct = d,
      "detect.dvfsFreqPct" => th.dvfsFreqPct = d,
      "detect.placementHotPct" => th.placementHotPct = d,
      "detect.placementBigShare" => th.placementBigShare = d,
      "detect.schedWaitUs" => th.schedWaitUs = d,
      "detect.gpuBusyPct" => th.gpuBusyPct = d,
      "detect.gpuLagFreqPct" => th.gpuLagFreqPct = d,
      "detect.gpuSatFreqPct" => th.gpuSatFreqPct = d,
      "detect.memPsiPct" => th.memPsiPct = d,
      "detect.memFullPct" => th.memFullPct = d,
      "detect.allocstallPerSec" => th.allocstallPerSec = d,
      "detect.swapPagesPerSec" => th.swapPagesPerSec = d,
      "detect.ioPsiPct" => th.ioPsiPct = d,
      "detect.ioAwaitMs" => th.ioAwaitMs = d,
      "detect.irqSkew" => th.irqSkew = d,
      "detect.targetFps" => th.targetFps = d,
      "detect.targetJankPct" => th.targetJankPct = d,
      _ => {}
    }
  }

  pub fn load(file: &str) -> PlanCfg {
    let mut p = PlanCfg::defaults();
    let Some(buf) = readReal(file, 16384).filter(|b| !b.is_empty()) else { return p };
    for line in buf.split('\n') {
      if line.starts_with('#') {
        continue;
      }
      if let Some((k, v)) = line.split_once('=') {
        p.setKey(trimEnd(k), trimEnd(v));
      }
    }
    p.windowSec = p.windowSec.max(3);
    p.sampleMs = p.sampleMs.max(200);
    p.maxTrials = p.maxTrials.min(maxCand as i64);
    p.loaded = true;
    p
  }
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn gameLines() {
    let g = parseGame("com.a.b 1 0 max 1 70 120").unwrap();
    assert!(g.tweaks && !g.dnd && g.thermal);
    assert_eq!((g.profile.as_str(), g.downscale, g.refresh), ("performance", 70, 120));
    assert!(parseGame("bad 1 0").is_none());
    assert!(parseGame("com.a.b 1").is_none());
  }
}
