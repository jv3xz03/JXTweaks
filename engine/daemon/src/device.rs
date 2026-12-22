// device.rs
//
// By Jv3xz0

use crate::util::*;

const qcomCodenames: [&str; 25] = [
  "kona", "lito", "lahaina", "shima", "yupik", "taro", "kalama", "pineapple", "bengal", "holi", "scuba", "trinket", "atoll",
  "msmnile", "parrot", "cape", "waipio", "crow", "sun", "khaje", "monaco", "blair", "diwali", "volcano", "kailua",
];

#[derive(Default, Clone, Copy, PartialEq)]
pub enum SocVendor {
  #[default]
  Unknown,
  Qualcomm,
  Mediatek,
  Unisoc,
  Exynos,
  Tensor,
  Kirin,
}

impl SocVendor {
  pub fn name(self) -> &'static str {
    ["unknown", "qualcomm", "mediatek", "unisoc", "exynos", "tensor", "kirin"][self as usize]
  }
}

#[derive(Default)]
pub struct Device {
  pub brand: String,
  pub model: String,
  pub release: String,
  pub kernel: String,
  pub socName: String,
  pub socPlatform: String,
  pub hardware: String,
  pub gpuName: String,
  pub gpuVendor: String,
  pub bootId: String,
  pub sdk: i64,
  pub soc: SocVendor,
}

fn prefixDigit(s: &str, p: &str) -> bool {
  s.strip_prefix(p).and_then(|r| r.bytes().next()).map(|c| c.is_ascii_digit()).unwrap_or(false)
}

fn classifyOne(s: &str) -> SocVendor {
  let has = |k: &str| s.contains(k);
  let pre = |k: &str| s.starts_with(k);
  if s.is_empty() {
    SocVendor::Unknown
  } else if has("mediatek") || prefixDigit(s, "mt") {
    SocVendor::Mediatek
  } else if has("unisoc") || has("sprd") || has("spreadtrum") || ["ums", "sp", "sc", "t6", "t7"].iter().any(|p| prefixDigit(s, p)) {
    SocVendor::Unisoc
  } else if s == "qcom"
    || has("qualcomm")
    || ["msm", "sdm", "apq", "qcs", "sdx"].iter().any(|p| pre(p))
    || prefixDigit(s, "sm")
    || qcomCodenames.contains(&s)
  {
    SocVendor::Qualcomm
  } else if pre("exynos") || pre("s5e") || pre("universal") || has("samsungexynos") {
    SocVendor::Exynos
  } else if prefixDigit(s, "gs") || s == "zuma" || s == "zumapro" {
    SocVendor::Tensor
  } else if pre("kirin") || prefixDigit(s, "hi") {
    SocVendor::Kirin
  } else {
    SocVendor::Unknown
  }
}

pub fn socClassify(man: &str, plat: &str, hw: &str, chip: &str) -> SocVendor {
  let low = |s: &str| clip(s, 47).to_ascii_lowercase();
  let m = low(man);
  let any = |keys: &[&str]| keys.iter().any(|k| m.contains(k));
  if any(&["qualcomm", "qti"]) {
    return SocVendor::Qualcomm;
  }
  if any(&["mediatek", "mtk"]) {
    return SocVendor::Mediatek;
  }
  if any(&["unisoc", "spreadtrum", "sprd"]) {
    return SocVendor::Unisoc;
  }
  if any(&["samsung", "exynos"]) {
    return SocVendor::Exynos;
  }
  if any(&["google"]) {
    return SocVendor::Tensor;
  }
  if any(&["hisilicon", "huawei"]) {
    return SocVendor::Kirin;
  }
  [plat, chip, hw].iter().map(|s| classifyOne(&low(s))).find(|v| *v != SocVendor::Unknown).unwrap_or_default()
}

fn prop(k: &str, n: usize) -> String {
  propGet(k, n).unwrap_or_default()
}

fn cpuInfoHardware() -> String {
  let buf = fsReadRaw("/proc/cpuinfo", 8192).unwrap_or_default();
  let Some(p) = buf.find("Hardware") else { return String::new() };
  let Some((_, rest)) = buf[p..].split_once(':') else { return String::new() };
  let line = rest.trim_start_matches([' ', '\t']).split('\n').next().unwrap_or("");
  trimEnd(clip(line, 47)).to_string()
}

fn setGpu(d: &mut Device, name: &str, path: &str) {
  let v = if hasText(name, "adreno") || hasText(path, "kgsl") {
    "adreno"
  } else if hasText(name, "mali") || hasText(path, "mali") {
    "mali"
  } else if hasText(name, "powervr") || hasText(name, "pvr") {
    "powervr"
  } else if hasText(name, "xclipse") {
    "xclipse"
  } else {
    "unknown"
  };
  d.gpuName = clip(name, 47).to_string();
  d.gpuVendor = v.to_string();
}

fn detectGpu(d: &mut Device) {
  let kgsl = [
    "/sys/class/kgsl/kgsl-3d0/gpu_model",
    "/sys/class/kgsl/kgsl-3d0/gpuinfo",
    "/sys/class/kgsl/kgsl-3d0/device/gpu_model",
  ];
  let mali = ["/sys/class/misc/mali0/device/gpuinfo", "/sys/devices/platform/mali/gpuinfo", "/sys/kernel/gpu/gpuinfo", "/sys/kernel/gpu/gpu_model"];
  for set in [&kgsl[..], &mali[..]] {
    if let Some(path) = fsFindFirst(set) {
      if let Some(b) = fsRead(&path, 160) {
        setGpu(d, &b, &path);
        return;
      }
    }
  }
  let tags = ["kgsl", "mali", "gpu", "g3d", "adreno"];
  let skip = ["bw", "bus", "ddr", "mem", "cache", "llcc", "cpu", "dvfsrc"];
  for root in ["/sys/class/kgsl", "/sys/class/devfreq", "/sys/devices/platform", "/sys/devices/platform/soc"] {
    for n in fsList(root, 256) {
      if skip.iter().any(|k| hasText(&n, k)) || !tags.iter().any(|k| hasText(&n, k)) {
        continue;
      }
      let dir = format!("{}/{}", root, n);
      let found = ["gpuinfo", "gpu_model", "gpu_info", "model"].iter().find_map(|f| fsRead(&format!("{}/{}", dir, f), 160));
      if let Some(b) = found {
        setGpu(d, &b, &dir);
        return;
      }
    }
  }
  let mut b = prop("ro.hardware.egl", 160);
  if b.is_empty() {
    b = prop("ro.hardware.vulkan", 160);
  }
  if !b.is_empty() && b != "emulation" {
    setGpu(d, &b, "");
    return;
  }
  logError!("GPU detection failed: no kgsl, mali or egl property found");
}

pub fn devDetect() -> Device {
  let mut d = Device {
    brand: prop("ro.product.brand", 32),
    model: prop("ro.product.model", 48),
    release: prop("ro.build.version.release", 16),
    sdk: atoi(&prop("ro.build.version.sdk", 16)),
    socName: prop("ro.soc.model", 48),
    socPlatform: prop("ro.board.platform", 32),
    hardware: prop("ro.hardware", 32),
    ..Device::default()
  };
  let man = prop("ro.soc.manufacturer", 48);
  let mut chip = prop("ro.hardware.chipname", 48);
  for key in ["ro.mediatek.platform", "ro.chipname"] {
    if chip.is_empty() {
      chip = prop(key, 48);
    }
  }
  d.soc = socClassify(&man, &d.socPlatform, &d.hardware, &chip);
  if d.soc == SocVendor::Unknown {
    let hw = cpuInfoHardware();
    if !hw.is_empty() {
      d.soc = classifyOne(&hw.to_ascii_lowercase());
      if d.soc != SocVendor::Unknown && chip.is_empty() {
        chip = hw;
      }
    }
  }
  if d.socName.is_empty() {
    d.socName = if chip.is_empty() { d.socPlatform.clone() } else { chip };
  }
  if d.socName.is_empty() {
    d.socName = d.hardware.clone();
  }
  if d.soc == SocVendor::Unknown {
    let or = |s: &str| if s.is_empty() { "none".to_string() } else { s.to_string() };
    logError!("SoC detection failed: no vendor signature (platform={} hardware={})", or(&d.socPlatform), or(&d.hardware));
  }
  d.kernel = fsRead("/proc/sys/kernel/osrelease", 64).unwrap_or_default();
  d.bootId = fsRead("/proc/sys/kernel/random/boot_id", 48).unwrap_or_default();
  if d.bootId.is_empty() {
    logError!("boot id unavailable: stale journal detection disabled");
  }
  detectGpu(&mut d);
  d
}
