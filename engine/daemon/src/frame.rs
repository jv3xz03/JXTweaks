// frame.rs
//
// By Jv3xz0

use crate::util::*;

const maxFrames: usize = 2048;
const maxLayers: usize = 12;
pub const histBins: usize = 256;

#[derive(Default, Clone, Copy)]
pub struct FrameStats {
  pub fps: f64,
  pub avgMs: f64,
  pub p50: f64,
  pub p90: f64,
  pub p95: f64,
  pub p99: f64,
  pub maxMs: f64,
  pub jankPct: f64,
  pub bigJankPct: f64,
  pub periodMs: f64,
  pub count: i64,
  pub freezes: i64,
  pub ok: bool,
}

pub struct FrameAcc {
  pub ts: Vec<i64>,
  pub last: i64,
  pub histStart: i64,
  pub histEnd: i64,
  misses: i64,
  fails: i64,
  mode: i64,
  layersSeen: usize,
  pub periodMs: f64,
  layer: String,
  pub hist: [u32; histBins],
}

impl Default for FrameAcc {
  fn default() -> FrameAcc {
    FrameAcc {
      ts: Vec::new(),
      last: 0,
      histStart: 0,
      histEnd: 0,
      misses: 0,
      fails: 0,
      mode: 0,
      layersSeen: 0,
      periodMs: 0.0,
      layer: String::new(),
      hist: [0; histBins],
    }
  }
}

#[derive(Default)]
pub struct FrameState {
  statsMode: bool,
  statsArmed: bool,
  statsBroken: bool,
  statsDry: i64,
}

fn statsCmd(args: &[&str]) -> bool {
  let mut av = vec!["dumpsys", "SurfaceFlinger", "--timestats"];
  av.extend_from_slice(args);
  shRun(&av, 3000, 1).0 == 0 && args.contains(&"-enable")
}

impl FrameState {
  pub fn reset(&mut self) {
    self.statsMode = false;
    self.statsBroken = false;
    self.statsDry = 0;
  }

  pub fn modeName(&self) -> &'static str {
    if self.statsBroken {
      "unavailable"
    } else if self.statsMode {
      "timestats"
    } else {
      "latency"
    }
  }

  pub fn begin(&mut self, a: &mut FrameAcc) {
    if !self.statsMode || self.statsBroken {
      return;
    }
    self.statsArmed = statsCmd(&["-clear", "-enable"]);
    if !self.statsArmed {
      self.statsBroken = true;
      logError!("SurfaceFlinger timestats could not be enabled: frame data unavailable");
      return;
    }
    a.mode = 1;
    a.histStart = nowMs();
  }

  pub fn sessionEnd(&mut self) {
    if self.statsArmed {
      statsCmd(&["-disable"]);
      self.statsArmed = false;
    }
  }

  pub fn end(&mut self, pkg: &str, a: &mut FrameAcc) {
    if a.mode == 1 {
      a.histEnd = nowMs();
      let (rc, out) = shRun(&["dumpsys", "SurfaceFlinger", "--timestats", "-dump"], 4000, 1048576);
      if rc == 0 && frameParseTimeStats(&out, pkg, &mut a.hist) > 0 {
        self.statsDry = 0;
        return;
      }
      self.statsDry += 1;
      if self.statsDry == 3 {
        logError!("SurfaceFlinger timestats listed no frames for {} in 3 windows: is the game rendering?", pkg);
      }
      return;
    }
    if a.ts.is_empty() && !self.statsMode && !self.statsBroken {
      self.statsMode = true;
      logSuccess!("frame source: --latency gave no frames for {} ({} matching layers), switching to timestats", pkg, a.layersSeen);
    }
  }
}

pub fn frameParseTimeStats(text: &str, pkg: &str, bins: &mut [u32; histBins]) -> i64 {
  let mut best = [0u32; histBins];
  let mut bestSum = 0u64;
  let mut matched = 0;
  *bins = [0; histBins];
  for block in text.split("layerName = ").skip(1) {
    let name = clip(block.split('\n').next().unwrap_or(""), 199);
    if !name.contains(pkg) || hasText(name, "Background") || hasText(name, "Splash") {
      continue;
    }
    let Some((_, h)) = block.split_once("present2present histogram is as below:") else { continue };
    let Some((_, body)) = h.split_once('\n') else { continue };
    let mut t = [0u32; histBins];
    let mut sum = 0u64;
    for tok in body.split('\n').next().unwrap_or("").split_whitespace() {
      let Some((ms, cnt)) = tok.split_once("ms=") else { continue };
      let (Ok(ms), Ok(cnt)) = (ms.parse::<i64>(), cnt.parse::<u32>()) else { continue };
      let i = ms.clamp(0, histBins as i64 - 1) as usize;
      t[i] = t[i].saturating_add(cnt);
      sum += cnt as u64;
    }
    matched += 1;
    if sum > bestSum {
      bestSum = sum;
      best = t;
    }
  }
  if bestSum == 0 {
    return 0;
  }
  *bins = best;
  matched
}

pub fn frameParseLatency(text: &str, max: usize) -> Option<(Vec<i64>, f64)> {
  let (period, used) = strtoll(text);
  if used == 0 || period <= 0 {
    return None;
  }
  let ts = text
    .split('\n')
    .skip(1)
    .filter_map(|l| {
      let v: Vec<i64> = l.split_whitespace().map_while(|x| x.parse().ok()).collect();
      (v.len() >= 3 && v[0] > 0 && v[1] > 0 && v[1] < 9_000_000_000_000_000_000).then(|| v[1])
    })
    .take(max)
    .collect();
  Some((ts, period as f64 / 1e6))
}

fn appendNew(acc: &mut FrameAcc, ts: &[i64]) -> usize {
  let mut added = 0;
  for &t in ts {
    if acc.ts.len() >= maxFrames {
      break;
    }
    if t > acc.last {
      acc.ts.push(t);
      acc.last = t;
      added += 1;
    }
  }
  added
}

fn latencyOf(layer: &str) -> Option<(Vec<i64>, f64)> {
  let (rc, out) = shRunLow(&["dumpsys", "SurfaceFlinger", "--latency", layer], 2500, 24576);
  if rc != 0 {
    return None;
  }
  frameParseLatency(&out, 160)
}

fn unwrapLayer(line: &str) -> &str {
  let Some(rest) = line.strip_prefix("RequestedLayerState{") else { return line };
  let cut = [" parentId=", " relativeParentId=", " z=", " layerStack="].iter().filter_map(|e| rest.find(e)).min();
  match cut.or_else(|| rest.rfind('}')) {
    Some(i) => &rest[..i],
    None => rest,
  }
}

fn pickLayer(pkg: &str, acc: &mut FrameAcc) -> bool {
  let deadline = nowMs() + 6000;
  let (rc, out) = shRunLow(&["dumpsys", "SurfaceFlinger", "--list"], 3000, 262144);
  if rc != 0 {
    return false;
  }
  let mut cand: Vec<String> = Vec::new();
  for line in out.split('\n') {
    let line = trimEnd(line);
    if !line.contains(pkg) || line.contains("Background") || line.contains("Splash") {
      continue;
    }
    let line = unwrapLayer(line);
    let surface = line.contains("SurfaceView");
    if cand.len() == maxLayers {
      if !surface {
        continue;
      }
      cand.pop();
    }
    let at = if surface { 0 } else { cand.len() };
    cand.insert(at, clip(line, 159).to_string());
  }
  acc.layersSeen = cand.len();
  let mut best: Option<(usize, usize)> = None;
  for (i, c) in cand.iter().enumerate() {
    if nowMs() >= deadline {
      break;
    }
    let Some((ts, _)) = latencyOf(c) else { continue };
    if best.map(|b| ts.len() > b.1).unwrap_or(true) {
      best = Some((i, ts.len()));
    }
    if ts.len() > 60 {
      break;
    }
  }
  match best {
    Some((i, n)) if n >= 1 => {
      acc.layer = cand.swap_remove(i);
      true
    }
    _ => false,
  }
}

fn forgetLayer(acc: &mut FrameAcc) {
  acc.layer.clear();
  acc.misses = 0;
}

// Returns the number of timestamps read, -1 when there is no data.
pub fn frameSample(pkg: &str, acc: &mut FrameAcc) -> i64 {
  if acc.mode == 1 {
    return -1;
  }
  if acc.layer.is_empty() {
    if acc.misses > 0 {
      acc.misses -= 1;
      return -1;
    }
    if !pickLayer(pkg, acc) {
      acc.fails += 1;
      acc.misses = if acc.fails < 4 { 3 } else if acc.fails < 7 { 12 } else { 40 };
      return -1;
    }
    acc.fails = 0;
  }
  let Some((ts, per)) = latencyOf(&acc.layer) else {
    acc.misses += 1;
    if acc.misses > 8 {
      forgetLayer(acc);
    }
    return -1;
  };
  if per > 0.0 {
    acc.periodMs = per;
  }
  if appendNew(acc, &ts) == 0 {
    acc.misses += 1;
    if acc.misses > 10 {
      forgetLayer(acc);
    }
  } else {
    acc.misses = 0;
  }
  ts.len() as i64
}

pub fn frameProbe() -> bool {
  let (rc, out) = shRun(&["dumpsys", "SurfaceFlinger", "--list"], 3000, 512);
  rc == 0 && !out.is_empty()
}

fn pct(s: &[f64], p: f64) -> f64 {
  let idx = p * (s.len() - 1) as f64;
  let lo = idx as usize;
  let fr = idx - lo as f64;
  if lo + 1 < s.len() { s[lo] * (1.0 - fr) + s[lo + 1] * fr } else { s[lo] }
}

fn histPct(h: &[u32; histBins], total: u64, p: f64) -> f64 {
  let want = p * total as f64;
  let mut run = 0u64;
  for (i, &c) in h.iter().enumerate() {
    run += c as u64;
    if run > 0 && run as f64 >= want {
      return i as f64;
    }
  }
  (histBins - 1) as f64
}

fn jankLim(period: f64) -> f64 {
  let target = 1000.0 / 60.0;
  let period = if period <= 0.0 { target } else { period };
  ((target / period - 0.1).ceil() + 0.5) * period
}

fn histStats(a: &FrameAcc, o: &mut FrameStats) {
  let span = (a.histEnd - a.histStart) as f64 / 1000.0;
  let (mut total, mut sum) = (0u64, 0.0);
  for (i, &c) in a.hist.iter().enumerate() {
    total += c as u64;
    sum += i as f64 * c as f64;
    if c > 0 {
      o.maxMs = i as f64;
    }
    if i >= 250 {
      o.freezes += c as i64;
    }
  }
  if total < 3 || span <= 0.0 {
    return;
  }
  o.count = total as i64 + 1;
  o.fps = total as f64 / span;
  o.avgMs = sum / total as f64;
  o.p50 = histPct(&a.hist, total, 0.5);
  o.p90 = histPct(&a.hist, total, 0.9);
  o.p95 = histPct(&a.hist, total, 0.95);
  o.p99 = histPct(&a.hist, total, 0.99);
  let lim = jankLim(a.periodMs);
  let (mut jank, mut big) = (0u64, 0u64);
  for (i, &c) in a.hist.iter().enumerate() {
    if i as f64 > lim {
      jank += c as u64;
    }
    if i as f64 > lim + 1000.0 / 60.0 {
      big += c as u64;
    }
  }
  o.jankPct = 100.0 * jank as f64 / total as f64;
  o.bigJankPct = 100.0 * big as f64 / total as f64;
  o.ok = true;
}

pub fn frameStatsCompute(a: &FrameAcc) -> FrameStats {
  let mut o = FrameStats { periodMs: a.periodMs, ..FrameStats::default() };
  if a.ts.len() < 3 {
    histStats(a, &mut o);
    return o;
  }
  let mut iv: Vec<f64> = a.ts.windows(2).map(|w| (w[1] - w[0]) as f64 / 1e6).filter(|&d| d > 0.0).collect();
  let sum: f64 = iv.iter().sum();
  o.freezes = iv.iter().filter(|&&d| d >= 250.0).count() as i64;
  let n = iv.len();
  if n < 2 {
    return o;
  }
  let span = (a.ts[a.ts.len() - 1] - a.ts[0]) as f64 / 1e9;
  iv.sort_by(f64::total_cmp);
  o.count = n as i64 + 1;
  o.fps = if span > 0.0 { n as f64 / span } else { 0.0 };
  o.avgMs = sum / n as f64;
  o.p50 = pct(&iv, 0.5);
  o.p90 = pct(&iv, 0.9);
  o.p95 = pct(&iv, 0.95);
  o.p99 = pct(&iv, 0.99);
  o.maxMs = iv[n - 1];
  let lim = jankLim(a.periodMs);
  o.jankPct = 100.0 * iv.iter().filter(|&&d| d > lim).count() as f64 / n as f64;
  o.bigJankPct = 100.0 * iv.iter().filter(|&&d| d > lim + 1000.0 / 60.0).count() as f64 / n as f64;
  o.ok = true;
  o
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn parsers() {
    let (ts, period) = frameParseLatency("16666666\n1 100 2\n0 0 0\n1 200 2\n", 8).unwrap();
    assert_eq!(ts, vec![100, 200]);
    assert!((period - 16.666666).abs() < 1e-9);
    let mut bins = [0; histBins];
    let text = "layerName = a.b.c#0\npresent2present histogram is as below:\n0ms=0 16ms=10 999ms=1\n";
    assert_eq!(frameParseTimeStats(text, "a.b.c", &mut bins), 1);
    assert_eq!((bins[16], bins[255]), (10, 1));
  }
}
