// ipc.rs
//
// By Jv3xz0

use std::fs::{self, Permissions};
use std::io::{Read, Write};
use std::os::unix::fs::PermissionsExt;
use std::os::unix::io::AsRawFd;
use std::os::unix::net::{UnixListener, UnixStream};
use std::time::Duration;

use crate::util::*;

pub fn ipcListen(path: &str) -> std::io::Result<UnixListener> {
  let _ = fs::remove_file(path);
  let l = UnixListener::bind(path)?;
  fs::set_permissions(path, Permissions::from_mode(0o600))?;
  Ok(l)
}

fn peerAllowed(s: &UnixStream) -> bool {
  let mut cr: libc::ucred = unsafe { std::mem::zeroed() };
  let mut len = std::mem::size_of::<libc::ucred>() as libc::socklen_t;
  let r = unsafe {
    libc::getsockopt(s.as_raw_fd(), libc::SOL_SOCKET, libc::SO_PEERCRED, (&mut cr as *mut libc::ucred).cast(), &mut len)
  };
  r == 0 && (cr.uid == 0 || cr.uid == unsafe { libc::geteuid() })
}

fn readUntil(s: &mut UnixStream, max: usize, deadline: i64, line: bool) -> Vec<u8> {
  let mut got = Vec::new();
  let mut tmp = [0u8; 4096];
  while got.len() + 1 < max && !(line && got.contains(&b'\n')) {
    let left = deadline - nowMs();
    if left <= 0 || s.set_read_timeout(Some(Duration::from_millis(left as u64))).is_err() {
      break;
    }
    let want = tmp.len().min(max - 1 - got.len());
    match s.read(&mut tmp[..want]) {
      Ok(0) | Err(_) => break,
      Ok(n) => got.extend_from_slice(&tmp[..n]),
    }
  }
  got
}

pub fn ipcServeOne(l: &UnixListener, handler: impl FnOnce(&str) -> String) {
  let Ok((mut s, _)) = l.accept() else { return };
  if !peerAllowed(&s) {
    logError!("IPC rejected: peer is not root");
    return;
  }
  let req = readUntil(&mut s, 512, nowMs() + 1000, true);
  let req = String::from_utf8_lossy(&req);
  let resp = handler(req.split('\n').next().unwrap_or(""));
  let _ = s.set_write_timeout(Some(Duration::from_millis(2000)));
  let _ = s.write_all(resp.as_bytes());
}

pub fn ipcRequest(path: &str, req: &str, max: usize, timeoutMs: i64) -> Option<String> {
  let deadline = nowMs() + timeoutMs;
  let mut s = UnixStream::connect(path).ok()?;
  s.write_all(format!("{}\n", req).as_bytes()).ok()?;
  Some(String::from_utf8_lossy(&readUntil(&mut s, max, deadline, false)).into_owned())
}
