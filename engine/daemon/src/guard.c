/*
guard.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <errno.h>
#include <sys/inotify.h>
#include <unistd.h>

static int gfd = -1;

int guardFd(void) { return gfd; }

void guardSync(const Engine *e) {
  int any = 0;
  for (int i = 0; i < e->n; i++) any += e->e[i].active && !e->e[i].blind && e->e[i].mode >= 0;
  if (!any) {
    if (gfd >= 0) close(gfd);
    gfd = -1;
    return;
  }
  if (gfd < 0 && (gfd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC)) < 0) return;
  for (int i = 0; i < e->n; i++) {
    const Entry *en = &e->e[i];
    if (en->active && !en->blind && en->mode >= 0) inotify_add_watch(gfd, en->real, IN_MODIFY | IN_ATTRIB);
  }
}

void guardDrain(void) {
  char buf[4096];
  while (gfd >= 0 && read(gfd, buf, sizeof buf) > 0) {
  }
}