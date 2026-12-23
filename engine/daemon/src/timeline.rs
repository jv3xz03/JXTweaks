// timeline.rs
//
// By Jv3xz0

use std::collections::VecDeque;

use crate::frame::*;
use crate::sysmon::{vmRead, VmStat};
use crate::util::*;

const maxPoints: usize = 600;
const stepMs: i64 = 1800;
const keepMs: i64 = 300000;

struct Point {
  sec: i64,
  fps: f64,
  worst: f64,
  cpu: f64,
  mem: f64,
  io: f64,
  temp: f64,
  rates: [f64; 5],
}

#[derive(Default)]
pub struct Timeline {
  pts: VecDeque<Point>,
  acc: FrameAcc,
  whole: FrameAcc,
  game: String,
  start: i64,
  lastAt: i64,
  stall: [i64; 3],
  prevVm: VmStat,
  vmAt: i64,
  freezeLogAt: i64,
  pub fresh: Option<[f64; 10]>,
}

impl Timeline {
  fn stallPct(&mut self, path: &str, k: usize, ms: f64) -> f64 {
    let Some(buf) = fsRead(path, 256) else { return 0.0 };
    let Some((_, t)) = buf.split_once("total=") else { return 0.0 };
    let total = atoi(t);
    let pct = if self.stall[k] != 0 && ms > 0.0 { (total - self.stall[k]) as f64 / (ms * 10.0) } else { 0.0 };
    self.stall[k] = total;
    pct
  }

  pub fn start(&mut self, pkg: &str, now: i64) {
    if self.game == pkg && now - self.lastAt < keepMs {
      return;
    }
    *self = Timeline { game: pkg.to_string(), start: now, lastAt: now, ..Timeline::default() };
  }

  pub fn tick(&mut self, pkg: &str, temp: f64, now: i64) {
    let gap = now - self.lastAt;
    if gap < stepMs {
      return;
    }
    if gap > 3 * stepMs {
      self.acc.ts.clear();
      self.prevVm.ok = false;
    }
    self.lastAt = now;
    let gapMs = gap as f64;
    let cpu = self.stallPct("/proc/pressure/cpu", 0, gapMs);
    let mem = self.stallPct("/proc/pressure/memory", 1, gapMs);
    let io = self.stallPct("/proc/pressure/io", 2, gapMs);
    let vm = vmRead();
    let got = frameSample(pkg, &mut self.acc);
    let n = self.acc.ts.len();
    if got < 0 || n < 2 {
      (self.prevVm, self.vmAt) = (vm, now);
      return;
    }
    let first = ((n - 1) as i64 >= got) as usize;
    if n - first < 2 {
      self.acc.ts.drain(..n - 1);
      return;
    }
    let mut worst = 0.0;
    for i in first + 1..n {
      let ms = (self.acc.ts[i] - self.acc.ts[i - 1]) as f64 / 1e6;
      worst = f64::max(worst, ms);
      let bin = if ms < (histBins - 1) as f64 { (ms + 0.5) as usize } else { histBins - 1 };
      self.whole.hist[bin] += 1;
    }
    let span = (self.acc.ts[n - 1] - self.acc.ts[first]) as f64 / 1e9;
    self.whole.histEnd += (span * 1000.0) as i64;
    let sec = (now - self.start) / 1000;
    let fps = if span > 0.0 { (n - 1 - first) as f64 / span } else { 0.0 };
    let prev = self.prevVm;
    let secs = (now - self.vmAt) as f64 / 1000.0;
    let rate = |a: u64, b: u64| if prev.ok && vm.ok { a.saturating_sub(b) as f64 / secs } else { f64::NAN };
    let rates = [
      rate(vm.pswpin + vm.pswpout, prev.pswpin + prev.pswpout),
      rate(vm.refault, prev.refault),
      rate(vm.majfault, prev.majfault),
      rate(vm.pgscanDirect, prev.pgscanDirect),
      rate(vm.allocstall, prev.allocstall),
    ];
    if worst >= 500.0 && prev.ok && vm.ok && (self.freezeLogAt == 0 || now - self.freezeLogAt >= 20000) {
      let [swap, refault, major, scan, stall] = rates;
      self.freezeLogAt = now;
      logSuccess!(
        "freeze {:.0} ms at {}:{:02} | pressure cpu {:.0}% mem {:.0}% io {:.0}% | per second: swap {:.0} pages, refault {:.0}, major fault {:.0}, direct scan {:.0}, alloc stall {:.0}",
        worst, sec / 60, sec % 60, cpu, mem, io, swap, refault, major, scan, stall
      );
    }
    (self.prevVm, self.vmAt) = (vm, now);
    self.fresh = Some([fps, worst, cpu, mem, io, rates[0], rates[1], rates[2], rates[3], rates[4]]);
    if self.pts.len() >= maxPoints {
      self.pts.pop_front();
    }
    self.pts.push_back(Point { sec, fps, worst, cpu, mem, io, temp, rates });
    self.acc.ts.drain(..n - 1);
  }

  pub fn stats(&mut self) -> FrameStats {
    self.whole.periodMs = self.acc.periodMs;
    frameStatsCompute(&self.whole)
  }

  pub fn text(&self) -> String {
    self
      .pts
      .iter()
      .map(|p| {
        let temp = if p.temp.is_nan() { "nan".to_string() } else { format!("{:.0}", p.temp) };
        let rates: String = p.rates.iter().map(|r| format!(",{:.0}", r)).collect();
        format!("{},{:.1},{:.0},{:.0},{:.0},{:.0},{}{}\n", p.sec, p.fps, p.worst, p.cpu, p.mem, p.io, temp, rates)
      })
      .collect()
  }
}
