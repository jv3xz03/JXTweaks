// soc.rs
//
// By Jv3xz0

use crate::cpu::{cpuTopKhz, maxCpus};
use crate::device::SocVendor;
use crate::engine::{engReadVal, Wr};
use crate::tweaks::maxWrites;
use crate::util::*;
use crate::Ctx;

const valLen: usize = 48;

fn add(l: &mut Vec<Wr>, path: &str, val: &str, restore: &str) {
  if l.len() < maxWrites {
    l.push(Wr { path: path.to_string(), val: val.to_string(), restore: restore.to_string() });
  }
}

fn put(l: &mut Vec<Wr>, path: &str, val: &str, restore: &str) {
  if fsExists(path) && fsCanWrite(path).is_ok() && fsRead(path, valLen).as_deref() != Some(val) {
    add(l, path, val, restore);
  }
}

fn pickClock(list: &str, level: i32) -> Option<String> {
  let mut v = parseNums(&fsRead(list, 1024)?, 64);
  if v.is_empty() {
    return None;
  }
  v.sort_by(f64::total_cmp);
  let top = v[v.len() - 1];
  let mut i = 0;
  while i < v.len() - 1 && (level > 1 || v[i] < top * 0.6) {
    i += 1;
  }
  Some(format!("{:.0}", v[i]))
}

fn floorTo(l: &mut Vec<Wr>, dir: &str, table: &str, top: &str, node: &str, level: i32) {
  let list = format!("{}/{}", dir, table);
  let Some(val) = pickClock(&list, 2) else { return };
  put(l, &format!("{}/{}", dir, top), &val, "");
  let path = format!("{}/{}", dir, node);
  let val = pickClock(&list, level).unwrap_or(val);
  if fsReadNum(&path).map(|cur| cur > atof(&val)).unwrap_or(false) {
    return;
  }
  put(l, &path, &val, "");
}

fn devfreq(tags: &[&str]) -> Vec<String> {
  fsList("/sys/class/devfreq", 128)
    .into_iter()
    .filter(|n| tags.iter().any(|t| hasText(n, t)))
    .map(|n| format!("/sys/class/devfreq/{}", n))
    .collect()
}

fn devfreqFloor(l: &mut Vec<Wr>, dir: &str, level: i32) {
  floorTo(l, dir, "available_frequencies", "max_freq", "min_freq", level);
}

fn maliDir() -> Option<String> {
  ["/sys/devices/platform", "/sys/devices/platform/soc"]
    .iter()
    .find_map(|r| fsFindTagged(r, &["mali"], &["bw", "bus", "ddr", "mem"]))
}

fn devfreqGov(l: &mut Vec<Wr>, tags: &[&str], level: i32) {
  for dir in devfreq(tags) {
    if level > 1 {
      put(l, &format!("{}/governor", dir), "performance", "");
    } else {
      devfreqFloor(l, &dir, level);
    }
  }
}

fn maliOn(l: &mut Vec<Wr>) {
  if let Some(dir) = maliDir() {
    put(l, &format!("{}/power_policy", dir), "always_on", "coarse_demand");
  }
}

fn qualcomm(l: &mut Vec<Wr>, level: i32) {
  devfreqGov(l, &["cpu-ddr-latfloor", "-lat", "cpu-cpu-ddr-bw", "cpu-cpu-llcc-bw"], level);
  for bus in ["LLCC", "L3", "DDR", "DDRQOS"] {
    let dir = format!("/sys/devices/system/cpu/bus_dcvs/{}", bus);
    for n in fsList(&dir, 32) {
      floorTo(l, &format!("{}/{}", dir, n), "../available_frequencies", "max_freq", "min_freq", level);
    }
  }
  devfreqFloor(l, "/sys/class/kgsl/kgsl-3d0/devfreq", level);
}

fn exynos(l: &mut Vec<Wr>, level: i32) {
  let table = if fsExists("/sys/kernel/gpu/gpu_available_frequencies") { "gpu_available_frequencies" } else { "gpu_freq_table" };
  floorTo(l, "/sys/kernel/gpu", table, "gpu_max_clock", "gpu_min_clock", level);
  maliOn(l);
}

fn tensor(l: &mut Vec<Wr>, level: i32) {
  if let Some(dir) = maliDir() {
    floorTo(l, &dir, "available_frequencies", "scaling_max_freq", "scaling_min_freq", level);
  }
}

fn cpuMask(s: &str) -> u64 {
  let mut m = 0;
  for part in s.split(',') {
    let (a, n) = strtoll(part);
    if n == 0 {
      break;
    }
    let b = part[n..].strip_prefix('-').map(atoi).unwrap_or(a);
    for c in a.max(0)..=b.min(maxCpus as i64 - 1) {
      m |= 1u64 << c;
    }
  }
  m
}

fn cpuText(m: u64) -> String {
  let mut parts = Vec::new();
  let mut i = 0;
  while i < maxCpus {
    if m >> i & 1 == 0 {
      i += 1;
      continue;
    }
    let mut j = i;
    while j + 1 < maxCpus && m >> (j + 1) & 1 == 1 {
      j += 1;
    }
    parts.push(if j > i { format!("{}-{}", i, j) } else { i.to_string() });
    i = j + 1;
  }
  parts.join(",")
}

fn narrow(l: &mut Vec<Wr>, group: &str, want: u64) {
  let path = format!("{}/{}/cpus", cpusetDir(), group);
  let Some(cur) = fsRead(&path, valLen) else { return };
  let have = cpuMask(&cur);
  let m = have & want;
  if m != 0 && m != have {
    put(l, &path, &cpuText(m), "");
  }
}

fn background(c: &Ctx, l: &mut Vec<Wr>) {
  let Some(low) = c.topo.pol.iter().min_by_key(|p| p.maxKhz) else { return };
  let little = low.cpus.iter().fold(0u64, |m, &i| m | 1 << i);
  let two = (0..maxCpus).filter(|i| little >> i & 1 == 1).take(2).fold(0u64, |m, i| m | 1 << i);
  narrow(l, "background", two);
  narrow(l, "restricted", two);
}

fn common(c: &Ctx, l: &mut Vec<Wr>) {
  for (path, val) in [
    ("/proc/sys/kernel/sched_schedstats", "0"),
    ("/proc/sys/kernel/task_cpustats_enable", "0"),
    ("/proc/sys/kernel/split_lock_mitigate", "0"),
    ("/proc/sys/vm/page-cluster", "0"),
    ("/proc/sys/vm/stat_interval", "120"),
  ] {
    put(l, path, val, "");
  }
  for name in &c.blk.name {
    put(l, &format!("/sys/block/{}/queue/add_random", name), "0", "");
  }
  background(c, l);
}

pub fn socPlan(c: &Ctx, level: i32) -> Vec<Wr> {
  let mut l = Vec::new();
  if level > 1 {
    for p in &c.topo.pol {
      let govs = fsRead(&format!("{}/scaling_available_governors", p.dir), 160);
      if govs.map(|g| hasText(&g, "performance")).unwrap_or(true) {
        put(&mut l, &format!("{}/scaling_governor", p.dir), "performance", "");
      }
      put(&mut l, &format!("{}/scaling_max_freq", p.dir), &cpuTopKhz(p).to_string(), "");
    }
  }
  common(c, &mut l);
  match c.dev.soc {
    SocVendor::Mediatek => devfreqGov(&mut l, &["mtk-dvfsrc-devfreq"], level),
    SocVendor::Qualcomm => qualcomm(&mut l, level),
    SocVendor::Exynos => exynos(&mut l, level),
    SocVendor::Tensor => tensor(&mut l, level),
    SocVendor::Unisoc => {
      for dir in devfreq(&[".gpu"]) {
        devfreqFloor(&mut l, &dir, level);
      }
    }
    _ => {}
  }
  floorTo(&mut l, "/sys/kernel/tegra_gpu", "available_frequencies", "gpu_cap_rate", "gpu_floor_rate", level);
  l
}

const neverTouch: [&str; 8] = ["shutdown", "battery", "charg", "lcd", "backlight", "modem", "camera", "flash"];

fn coolingThrottles(kind: &str) -> bool {
  !neverTouch.iter().any(|k| hasText(kind, k)) && ["cpu", "gpu", "mali", "devfreq"].iter().any(|k| hasText(kind, k))
}

fn zoneDisableable(root: &str, zone: &str) -> bool {
  let Some(kind) = fsRead(&format!("{}/{}/type", root, zone), valLen) else { return false };
  if neverTouch.iter().any(|k| hasText(&kind, k)) {
    return false;
  }
  let path = format!("{}/{}/mode", root, zone);
  fsRead(&path, valLen).as_deref() == Some("enabled") && fsCanWrite(&path).is_ok()
}

fn coolingRelease(l: &mut Vec<Wr>, root: &str) {
  for n in fsList(root, 128).iter().filter(|n| n.starts_with("cooling_device")) {
    let Some(kind) = fsRead(&format!("{}/{}/type", root, n), 48) else { continue };
    if !coolingThrottles(&kind) {
      continue;
    }
    let path = format!("{}/{}/cur_state", root, n);
    if fsExists(&path) && fsCanWrite(&path).is_ok() {
      add(l, &path, "0", "");
    }
  }
}

fn thermalPolicy(l: &mut Vec<Wr>) {
  for root in ["/sys/class/thermal", "/sys/devices/virtual/thermal"] {
    let names = fsList(root, 128);
    if names.is_empty() {
      continue;
    }
    for n in names.iter().filter(|n| n.starts_with("thermal_zone")) {
      let path = format!("{}/{}/policy", root, n);
      let Some(cur) = fsRead(&path, valLen) else { continue };
      let avail = fsRead(&format!("{}/{}/available_policies", root, n), 160);
      if avail.map(|a| hasText(&a, "user_space")).unwrap_or(false) {
        if cur != "user_space" {
          put(l, &path, "user_space", "");
        }
      } else if zoneDisableable(root, n) {
        put(l, &format!("{}/{}/mode", root, n), "disabled", "");
      } else if cur != "step_wise" {
        put(l, &path, "step_wise", "");
      }
    }
    coolingRelease(l, root);
    break;
  }
}

fn ppmThermal(l: &mut Vec<Wr>) {
  let Some(buf) = fsRead("/proc/ppm/policy_status", 2048) else { return };
  for line in buf.lines() {
    if (!line.contains("THERMAL") && !line.contains("PWR_THRO")) || !line.contains("enabled") {
      continue;
    }
    let Some(rest) = line.strip_prefix('[') else { continue };
    let (id, n) = strtoll(rest);
    if n == 0 {
      continue;
    }
    put(l, "/proc/ppm/policy_status", &format!("{} 0", id), &format!("{} 1", id));
  }
}

pub fn socPpm() -> Vec<Wr> {
  let mut l = Vec::new();
  ppmThermal(&mut l);
  l
}

pub fn socThermal(c: &Ctx) -> Vec<Wr> {
  let mut l = Vec::new();
  if c.dev.soc == SocVendor::Mediatek {
    put(&mut l, "/sys/kernel/eara_thermal/enable", "0", "1");
    ppmThermal(&mut l);
    for k in ["ignore_thermal_protect", "ignore_batt_percent", "ignore_pbm_limited", "ignore_batt_oc", "ignore_low_batt"] {
      put(&mut l, "/proc/gpufreq/gpufreq_power_limited", &format!("{} 1", k), &format!("{} 0", k));
    }
    put(&mut l, "/proc/mtk_batoc_throttling/battery_oc_protect_stop", "stop 1", "stop 0");
  }
  if c.dev.soc == SocVendor::Qualcomm {
    put(&mut l, "/sys/class/kgsl/kgsl-3d0/throttling", "0", "1");
    put(&mut l, "/sys/module/msm_thermal/parameters/enabled", "N", "Y");
  }
  for s in ["thermald", "thermal_manager", "thermal", "thermal-engine", "vendor.thermal-engine", "mi_thermald"] {
    let path = format!("svc:{}", s);
    if engReadVal(&path).as_deref() == Some("running") {
      add(&mut l, &path, "stopped", "");
    }
  }
  for p in &c.topo.pol {
    let val = format!("cpu{} {}", p.cpus[0], p.maxKhz);
    put(&mut l, "/sys/devices/virtual/thermal/thermal_message/cpu_limits", &val, &val);
  }
  thermalPolicy(&mut l);
  if engReadVal("thermal:status").is_some() {
    add(&mut l, "thermal:status", "0", "");
  }
  l
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn cpuLists() {
    assert_eq!(cpuMask("0-2,4"), 0b10111);
    assert_eq!(cpuText(0b10111), "0-2,4");
  }
}
