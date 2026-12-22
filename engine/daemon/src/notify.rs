// notify.rs
//
// By Jv3xz0

use std::os::unix::process::CommandExt;
use std::path::Path;
use std::process::{Command, Stdio};

use crate::util::*;

const shellUid: u32 = 2000;
const probeMs: i64 = 2500;
const postMs: i64 = 4000;
const retryMs: i64 = 60000;

#[derive(Default)]
pub struct Notify {
  ready: bool,
  warned: bool,
  retryAt: i64,
}

fn postAs(uid: u32, msg: &str) -> bool {
  let bin = if Path::new("/system/bin/cmd").exists() { "/system/bin/cmd" } else { "cmd" };
  let mut c = Command::new(bin);
  c.args(["notification", "post", "-t", "JX Tweaks", "jxtweaks", msg]);
  c.stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null());
  if uid > 0 {
    c.uid(uid).gid(uid);
  }
  let Ok(mut child) = c.spawn() else { return false };
  let end = nowMs() + postMs;
  while nowMs() < end {
    if let Ok(Some(st)) = child.try_wait() {
      return st.success();
    }
    sleepMs(50);
  }
  let _ = child.kill();
  let _ = child.wait();
  false
}

impl Notify {
  fn isReady(&mut self) -> bool {
    let now = nowMs();
    if self.ready {
      return true;
    }
    if now < self.retryAt {
      return false;
    }
    self.retryAt = now + retryMs;
    let (rc, out) = shRun(&["cmd", "notification", "help"], probeMs, 8192);
    if rc >= 0 && out.contains("post ") {
      self.ready = true;
      return true;
    }
    if !self.warned {
      self.warned = true;
      logError!("notifications unavailable: cmd notification post not supported yet, retrying later");
    }
    false
  }

  // Double fork: the post must not block the daemon and must survive its exit.
  pub fn post(&mut self, what: &str, pkg: &str) {
    if !self.isReady() {
      return;
    }
    let msg = format!("{}: {}", what, pkg);
    unsafe {
      let pid = libc::fork();
      if pid < 0 {
        return;
      }
      if pid > 0 {
        libc::waitpid(pid, std::ptr::null_mut(), 0);
        return;
      }
      if libc::fork() != 0 {
        libc::_exit(0);
      }
      libc::setsid();
      if !postAs(shellUid, &msg) {
        postAs(0, &msg);
      }
      libc::_exit(0);
    }
  }
}
