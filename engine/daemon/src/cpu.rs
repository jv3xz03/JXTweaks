// cpu.rs
//
// By Jv3xz0

use crate::util::*;

pub const maxCpus: usize = 32;
pub const maxPolicies: usize = 8;
const maxFreqs: usize = 64;
const maxThr: usize = 256;
pub const maxProcs: usize = 1536;

const roleNames: [&str; 5] = ["little", "mid", "big", "prime", "uniform"];
const roleLittle: usize = 0;
const roleMid: usize = 1;
const roleBig: usize = 2;
const rolePrime: usize = 3;
const roleUniform: usize = 4;

pub fn cpuRoleName(r: usize) -> &'static str {
  roleNames[if r <= roleUniform { r } else { roleUniform }]
}

#[derive(Default)]
pub struct Policy {
  pub id: i64,
  pub cpus: Vec<usize>,
  pub freqs: Vec<i64>,
  pub role: usize,
  pub hasCap: bool,
  pub minKhz: i64,
  pub maxKhz: i64,
  pub capacity: f64,
  pub dir: String,
  pub governor: String,
  pub rateFile: String,
  pub rateDir: String,
  pub rateNote: String,
}

#[derive(Default)]
pub struct CpuTopo {
  pub pol: Vec<Policy>,
  pub cpuPol: [Option<usize>; maxCpus],
  pub nCpu: usize,
}

impl CpuTopo {
  pub fn isBig(&self, cpu: i64) -> bool {
    if cpu < 0 || cpu as usize >= maxCpus {
      return false;
    }
    self.cpuPol[cpu as usize].map(|i| self.pol[i].role >= roleBig).unwrap_or(false)
  }
}

fn assignRoles(t: &mut CpuTopo) {
  let n = t.pol.len();
  let useCap = t.pol.iter().all(|p| p.hasCap);
  let mut order: Vec<usize> = (0..n).collect();
  let key = |i: usize| if useCap { t.pol[i].capacity } else { t.pol[i].maxKhz as f64 };
  order.sort_by(|&a, &b| key(a).total_cmp(&key(b)));
  let topSmall = t.pol[order[n - 1]].cpus.len() <= 2;
  for (r, &i) in order.iter().enumerate() {
    let mut role = if n == 1 {
      roleUniform
    } else if r == 0 {
      roleLittle
    } else if r == n - 1 {
      if topSmall && n >= 3 { rolePrime } else { roleBig }
    } else if r + 2 == n && topSmall {
      roleBig
    } else {
      roleMid
    };
    if n == 2 && r == 1 {
      role = roleBig;
    }
    t.pol[i].role = role;
  }
}

fn readFreqList(p: &mut Policy) {
  let nums = fsReadRaw(&format!("{}/scaling_available_frequencies", p.dir), 1024)
    .map(|b| parseNums(&b, maxFreqs))
    .unwrap_or_default();
  p.freqs = if nums.is_empty() {
    cpuTisRead(p).into_iter().map(|e| e.0).collect()
  } else {
    nums.into_iter().map(|v| v as i64).collect()
  };
  p.freqs.sort();
}

pub fn cpuTopKhz(p: &Policy) -> i64 {
  let hw = fsReadNum(&format!("{}/cpuinfo_max_freq", p.dir)).filter(|&v| v > 0.0).unwrap_or(p.maxKhz as f64);
  let top = p.freqs.iter().copied().filter(|&f| f > 0 && f as f64 <= hw).max().unwrap_or(0);
  if top > 0 { top } else { hw as i64 }
}

fn rateRank(n: &str) -> i32 {
  if n == "up_rate_limit_us" {
    3
  } else if n == "rate_limit_us" {
    2
  } else if n.len() > 13 && n.ends_with("rate_limit_us") && !n.starts_with("down") {
    1
  } else {
    0
  }
}

fn findRate(p: &mut Policy) {
  let dirs = [
    format!("{}/{}", p.dir, p.governor),
    format!("{}/schedutil", p.dir),
    format!("{}/sugov_ext", p.dir),
    format!("/sys/devices/system/cpu/cpufreq/{}", p.governor),
  ];
  let mut tunables = String::new();
  let mut bestRank = 0;
  let mut seen = false;
  for (d, dir) in dirs.iter().enumerate() {
    if dirs[..d].contains(dir) || !fsExists(dir) {
      continue;
    }
    seen = true;
    for (i, name) in fsList(dir, 64).iter().enumerate() {
      let r = rateRank(name);
      if r > bestRank {
        bestRank = r;
        p.rateDir = dir.clone();
        p.rateFile = name.clone();
      } else if r == 0 && i < 12 && tunables.len() + name.len() + 3 < 48 {
        if !tunables.is_empty() {
          tunables += ", ";
        }
        tunables += name;
      }
    }
    if bestRank > 0 {
      return;
    }
  }
  p.rateDir.clear();
  p.rateFile.clear();
  p.rateNote = if seen {
    format!("found: {}", if tunables.is_empty() { "none" } else { &tunables })
  } else {
    "no tunables directory".to_string()
  };
}

fn addPolicy(t: &mut CpuTopo, dir: String, id: i64, dedupe: bool) {
  let Some(buf) = fsRead(&format!("{}/related_cpus", dir), 256).or_else(|| fsRead(&format!("{}/affected_cpus", dir), 256)) else {
    return;
  };
  let mut p = Policy { id, dir, ..Policy::default() };
  p.cpus = parseNums(&buf, maxCpus).into_iter().filter(|&v| v >= 0.0 && v < maxCpus as f64).map(|v| v as usize).collect();
  if p.cpus.is_empty() {
    return;
  }
  if dedupe {
    if p.cpus.iter().any(|&c| t.cpuPol[c].is_some()) {
      return;
    }
    p.id = p.cpus[0] as i64;
  }
  let read = |dir: &str, f: &str| fsReadNum(&format!("{}/{}", dir, f));
  let Some(cap) = read(&p.dir, "cpuinfo_max_freq")
    .filter(|&v| v > 0.0)
    .or_else(|| read(&p.dir, "scaling_max_freq").filter(|&v| v > 0.0))
  else {
    logError!("cpufreq {}: max frequency unreadable, cluster skipped", p.dir);
    return;
  };
  p.maxKhz = cap as i64;
  p.minKhz = read(&p.dir, "cpuinfo_min_freq").or_else(|| read(&p.dir, "scaling_min_freq")).unwrap_or(0.0) as i64;
  p.governor = fsRead(&format!("{}/scaling_governor", p.dir), 24).unwrap_or_default();
  if let Some(c) = fsReadNum(&format!("/sys/devices/system/cpu/cpu{}/cpu_capacity", p.cpus[0])) {
    p.capacity = c;
    p.hasCap = c > 0.0;
  }
  readFreqList(&mut p);
  p.maxKhz = cpuTopKhz(&p);
  if !p.governor.is_empty() {
    findRate(&mut p);
  }
  for &c in &p.cpus {
    t.cpuPol[c] = Some(t.pol.len());
    t.nCpu = t.nCpu.max(c + 1);
  }
  t.pol.push(p);
}

pub fn cpuDiscover() -> CpuTopo {
  let mut t = CpuTopo::default();
  for n in fsList("/sys/devices/system/cpu/cpufreq", 24) {
    if t.pol.len() >= maxPolicies {
      break;
    }
    if let Some(id) = n.strip_prefix("policy") {
      addPolicy(&mut t, format!("/sys/devices/system/cpu/cpufreq/{}", n), atoi(id), false);
    }
  }
  if t.pol.is_empty() {
    for n in fsList("/sys/devices/system/cpu", 64) {
      if t.pol.len() >= maxPolicies {
        break;
      }
      let Some(id) = n.strip_prefix("cpu").filter(|r| r.starts_with(|c: char| c.is_ascii_digit())) else { continue };
      let dir = format!("/sys/devices/system/cpu/{}/cpufreq", n);
      if fsExists(&dir) {
        addPolicy(&mut t, dir, atoi(id), true);
      }
    }
  }
  if t.pol.is_empty() {
    logError!("cpufreq policies not found: CPU tweaks and DVFS analysis unavailable");
  } else {
    assignRoles(&mut t);
  }
  t
}

#[derive(Default, Clone, Copy)]
pub struct CpuStat {
  pub busy: [u64; maxCpus],
  pub total: [u64; maxCpus],
  pub n: usize,
}

pub fn cpuStatRead() -> Option<CpuStat> {
  let buf = fsReadRaw("/proc/stat", 65536)?;
  let mut s = CpuStat::default();
  for line in buf.lines() {
    let Some(rest) = line.strip_prefix("cpu") else { break };
    if !rest.starts_with(|c: char| c.is_ascii_digit()) {
      continue;
    }
    let mut it = rest.split_whitespace().map_while(|x| x.parse::<u64>().ok());
    let Some(id) = it.next().map(|v| v as usize).filter(|&v| v < maxCpus) else { continue };
    let mut v = [0u64; 8];
    let mut got = 0;
    for (slot, x) in v.iter_mut().zip(it) {
      *slot = x;
      got += 1;
    }
    if got < 4 {
      continue;
    }
    s.busy[id] = v[0] + v[1] + v[2] + v[5] + v[6] + v[7];
    s.total[id] = s.busy[id] + v[3] + v[4];
    s.n = s.n.max(id + 1);
  }
  (s.n > 0).then_some(s)
}

pub fn cpuUtil(a: &CpuStat, b: &CpuStat) -> [f64; maxCpus] {
  std::array::from_fn(|i| {
    if b.total[i] > a.total[i] {
      100.0 * b.busy[i].wrapping_sub(a.busy[i]) as f64 / (b.total[i] - a.total[i]) as f64
    } else {
      f64::NAN
    }
  })
}

pub fn cpuCurKhz(p: &Policy) -> i64 {
  fsReadNum(&format!("{}/scaling_cur_freq", p.dir))
    .or_else(|| fsReadNum(&format!("{}/cpuinfo_cur_freq", p.dir)))
    .map(|v| v as i64)
    .unwrap_or(-1)
}

pub fn cpuTisRead(p: &Policy) -> Vec<(i64, u64)> {
  let buf = fsReadRaw(&format!("{}/stats/time_in_state", p.dir), 2048).unwrap_or_default();
  buf
    .lines()
    .filter_map(|l| {
      let mut it = l.split_whitespace();
      Some((it.next()?.parse().ok()?, it.next()?.parse().ok()?))
    })
    .take(maxFreqs)
    .collect()
}

pub fn cpuTisAvgKhz(a: &[(i64, u64)], b: &[(i64, u64)]) -> f64 {
  if a.is_empty() || a.len() != b.len() {
    return f64::NAN;
  }
  let (mut w, mut tot) = (0.0, 0.0);
  for (x, y) in a.iter().zip(b) {
    if y.1 < x.1 {
      return f64::NAN;
    }
    let dt = (y.1 - x.1) as f64;
    w += dt * x.0 as f64;
    tot += dt;
  }
  if tot > 0.0 { w / tot } else { f64::NAN }
}

struct Stat<'a> {
  comm: &'a str,
  tok: Vec<&'a str>,
}

fn statFields(buf: &str) -> Option<Stat<'_>> {
  let lp = buf.find('(')?;
  let rp = buf.rfind(')')?;
  if rp < lp {
    return None;
  }
  Some(Stat { comm: &buf[lp + 1..rp], tok: buf[rp + 1..].split_whitespace().take(64).collect() })
}

fn ticks(s: &Stat) -> u64 {
  s.tok[11].parse::<u64>().unwrap_or(0) + s.tok[12].parse::<u64>().unwrap_or(0)
}

#[derive(Default)]
pub struct Thr {
  pub tid: i64,
  pub comm: String,
  pub ticks: u64,
  pub waitNs: u64,
  pub slices: u64,
}

pub fn thrRead(pid: i64) -> Vec<Thr> {
  let mut out = Vec::new();
  for n in fsList(&format!("/proc/{}/task", pid), maxThr) {
    let Some(buf) = fsReadRaw(&format!("/proc/{}/task/{}/stat", pid, n), 1024) else { continue };
    let Some(s) = statFields(&buf).filter(|s| s.tok.len() >= 37) else { continue };
    let mut t = Thr { tid: atoi(&n), comm: clip(s.comm, 15).to_string(), ticks: ticks(&s), ..Thr::default() };
    if let Some(sched) = fsReadRaw(&format!("/proc/{}/task/{}/schedstat", pid, n), 1024) {
      let v: Vec<u64> = sched.split_whitespace().map_while(|x| x.parse().ok()).collect();
      if v.len() >= 3 {
        t.waitNs = v[1];
        t.slices = v[2];
      }
    }
    out.push(t);
  }
  out
}

#[derive(Default)]
pub struct Place {
  pub tid: i64,
  pub hits: u32,
  pub big: u32,
}

pub fn thrPlaceSample(pid: i64, acc: &mut Vec<Place>, topo: &CpuTopo) {
  for n in fsList(&format!("/proc/{}/task", pid), maxThr) {
    let tid = atoi(&n);
    let Some(buf) = fsReadRaw(&format!("/proc/{}/task/{}/stat", pid, n), 1024) else { continue };
    let Some(s) = statFields(&buf).filter(|s| s.tok.len() >= 37) else { continue };
    let k = match acc.iter().position(|p| p.tid == tid) {
      Some(k) => k,
      None if acc.len() >= maxThr => continue,
      None => {
        acc.push(Place { tid, ..Place::default() });
        acc.len() - 1
      }
    };
    acc[k].hits += 1;
    if topo.isBig(atoi(s.tok[36])) {
      acc[k].big += 1;
    }
  }
}

pub struct Proc {
  pub pid: i64,
  pub comm: String,
  pub ticks: u64,
}

pub fn procScan() -> Vec<Proc> {
  let mut out = Vec::new();
  for n in fsList("/proc", maxProcs) {
    if !n.starts_with(|c: char| c.is_ascii_digit()) {
      continue;
    }
    let Some(buf) = fsReadRaw(&format!("/proc/{}/stat", n), 1024) else { continue };
    let Some(s) = statFields(&buf).filter(|s| s.tok.len() >= 13) else { continue };
    out.push(Proc { pid: atoi(&n), comm: clip(s.comm, 15).to_string(), ticks: ticks(&s) });
  }
  out
}
