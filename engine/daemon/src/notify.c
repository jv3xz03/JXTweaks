/*
notify.c

By Jv3xz0

03-19-2000
*/

#include "jx.h"
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { shellUid = 2000, probeMs = 2500, postMs = 4000, retryMs = 60000 };

static int notifyReady(void) {
  static int ready, warned;
  static int64_t retryAt;
  char out[8192];
  char *av[] = { "cmd", "notification", "help", NULL };
  int64_t now = nowMs();
  if (ready) return 1;
  if (now < retryAt) return 0;
  retryAt = now + retryMs;
  if (shRun(av, probeMs, out, sizeof out) >= 0 && strstr(out, "post ")) {
    ready = 1;
    return 1;
  }
  if (!warned) {
    warned = 1;
    logError("notifications unavailable: cmd notification post not supported yet, retrying later");
  }
  return 0;
}

static int postAs(int uid, const char *msg) {
  char *av[] = { "cmd", "notification", "post", "-t", "JX Tweaks", "jxtweaks", (char *)msg, NULL };
  pid_t pid = fork();
  int st = 0;
  if (pid < 0) return -1;
  if (pid == 0) {
    int dn = open("/dev/null", O_RDWR);
    if (uid > 0 && (setgroups(0, NULL) || setgid(uid) || setuid(uid))) _exit(126);
    dup2(dn, 0);
    dup2(dn, 1);
    dup2(dn, 2);
    execv("/system/bin/cmd", av);
    execvp("cmd", av);
    _exit(127);
  }
  for (int waited = 0; waited < postMs; waited += 50) {
    if (waitpid(pid, &st, WNOHANG) == pid) return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    usleep(50000);
  }
  kill(pid, SIGKILL);
  waitpid(pid, &st, 0);
  return -1;
}

void notifyPost(const char *what, const char *pkg) {
  char msg[pkgLen + 64];
  pid_t pid;
  if (!notifyReady()) return;
  snprintf(msg, sizeof msg, "%s: %s", what, pkg);
  pid = fork();
  if (pid < 0) return;
  if (pid > 0) {
    waitpid(pid, NULL, 0);
    return;
  }
  if (fork() != 0) _exit(0);
  setsid();
  if (postAs(shellUid, msg) != 0) postAs(0, msg);
  _exit(0);
}