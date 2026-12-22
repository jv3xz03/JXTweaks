// guard.rs
//
// By Jv3xz0

use crate::engine::Engine;

pub struct Guard {
  pub fd: i32,
}

impl Guard {
  fn close(&mut self) {
    if self.fd >= 0 {
      unsafe { libc::close(self.fd) };
      self.fd = -1;
    }
  }

  pub fn sync(&mut self, e: &Engine) {
    if !e.e.iter().any(|x| x.watchable().is_some()) {
      self.close();
      return;
    }
    if self.fd < 0 {
      self.fd = unsafe { libc::inotify_init1(libc::IN_NONBLOCK | libc::IN_CLOEXEC) };
      if self.fd < 0 {
        return;
      }
    }
    for path in e.e.iter().filter_map(|x| x.watchable()) {
      unsafe { libc::inotify_add_watch(self.fd, path.as_ptr(), libc::IN_MODIFY | libc::IN_ATTRIB) };
    }
  }

  pub fn drain(&self) {
    let mut buf = [0u8; 4096];
    while self.fd >= 0 && unsafe { libc::read(self.fd, buf.as_mut_ptr().cast(), buf.len()) } > 0 {}
  }
}

impl Drop for Guard {
  fn drop(&mut self) {
    self.close();
  }
}
