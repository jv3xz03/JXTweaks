#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <time.h>
#include <unistd.h>
#include <initializer_list>
#include "zygisk.hpp"

static bool validPkg(const char *p) {
  if (!*p || *p == '.') return false;
  for (; *p; p++)
    if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._", *p)) return false;
  return true;
}

static ssize_t readFile(const char *path, char *buf, size_t size) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return 0;
  ssize_t n = read(fd, buf, size);
  close(fd);
  return n > 0 ? n : 0;
}

struct Request {
  char pkg[128];
  pid_t pid;
};

static constexpr char codm[] = "com.garena.game.codm";
static constexpr char memFile[] = "/data/adb/jxtweaks/meminfo";

static bool writeMeminfo() {
  FILE *in = fopen("/proc/meminfo", "re");
  if (!in) return false;
  FILE *out = fopen(memFile, "we");
  if (!out) {
    fclose(in);
    return false;
  }
  char line[128];
  while (fgets(line, sizeof line, in)) {
    long kb = !strncmp(line, "MemTotal:", 9) ? 1996800 : !strncmp(line, "MemFree:", 8) ? 102400 : !strncmp(line, "MemAvailable:", 13) ? 819200 : 0;
    if (kb) fprintf(out, "%.16s%8ld kB\n", line, kb);
    else fputs(line, out);
  }
  fclose(in);
  static constexpr char label[] = "u:object_r:system_file:s0";
  bool ok = !fchmod(fileno(out), 0644) && !fsetxattr(fileno(out), "security.selinux", label, sizeof label, 0);
  return !fclose(out) && ok;
}

static bool mountMeminfo(pid_t pid) {
  char path[32];
  snprintf(path, sizeof path, "/proc/%d/ns/mnt", pid);
  pid_t child = fork();
  if (child == 0) {
    int ns = open(path, O_RDONLY | O_CLOEXEC);
    _exit(ns < 0 || setns(ns, CLONE_NEWNS) || mount(memFile, "/proc/meminfo", nullptr, MS_BIND, nullptr));
  }
  int status = 1;
  return child > 0 && waitpid(child, &status, 0) == child && !status;
}

static void logLine(char level, const char *text) {
  FILE *log = fopen("/data/adb/jxtweaks/jx.log", "ae");
  if (!log) return;
  fprintf(log, "%ld\t%c\t%s\n", static_cast<long>(time(nullptr)), level, text);
  fclose(log);
}

static void companion(int client) {
  Request req = {};
  char line[256] = {}, path[192], boot[64];
  if (read(client, &req, sizeof req) != sizeof req) return;
  req.pkg[sizeof req.pkg - 1] = 0;
  ssize_t n = readFile("/proc/sys/kernel/random/boot_id", boot, sizeof boot);
  int mark = open("/data/adb/jxtweaks/.zygisk", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (mark >= 0) {
    write(mark, boot, n);
    close(mark);
  }
  if (validPkg(req.pkg)) {
    snprintf(path, sizeof path, "/data/adb/jxtweaks/spoof/%s", req.pkg);
    readFile(path, line, sizeof line - 1);
  }
  if (req.pid > 0 && !strcmp(req.pkg, codm) && !access("/data/adb/jxtweaks/boxloot", F_OK)) {
    bool ok = writeMeminfo() && mountMeminfo(req.pid);
    logLine(ok ? 'S' : 'E', ok ? "boxloot: reporting 2 GB to CODM" : "boxloot: meminfo mount failed");
  }
  write(client, line, sizeof line);
}

class JxSpoof : public zygisk::ModuleBase {
 public:
  void onLoad(zygisk::Api *a, JNIEnv *e) override {
    api = a;
    env = e;
  }

  void preAppSpecialize(zygisk::AppSpecializeArgs *args) override {
    api->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
    const char *name = env->GetStringUTFChars(args->nice_name, nullptr);
    if (!name) return;
    Request req = {};
    char line[256] = {};
    snprintf(req.pkg, sizeof req.pkg, "%.*s", static_cast<int>(strcspn(name, ":")), name);
    env->ReleaseStringUTFChars(args->nice_name, name);
    int fd = api->connectCompanion();
    if (fd < 0) return;
    if (!strcmp(req.pkg, codm) && !unshare(CLONE_NEWNS) && !mount(nullptr, "/", nullptr, MS_SLAVE | MS_REC, nullptr)) req.pid = getpid();
    if (write(fd, &req, sizeof req) == sizeof req && read(fd, line, sizeof line - 1) > 0 && *line) apply(line);
    close(fd);
  }

  void preServerSpecialize(zygisk::ServerSpecializeArgs *) override {
    api->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
  }

 private:
  zygisk::Api *api = nullptr;
  JNIEnv *env = nullptr;

  void apply(char *line) {
    jclass build = env->FindClass("android/os/Build");
    for (const char *key : {"MANUFACTURER", "BRAND", "MODEL", "DEVICE", "PRODUCT"}) {
      const char *value = strsep(&line, "|\n");
      if (!value || !*value) break;
      jfieldID field = env->GetStaticFieldID(build, key, "Ljava/lang/String;");
      jstring text = env->NewStringUTF(value);
      env->SetStaticObjectField(build, field, text);
      env->DeleteLocalRef(text);
    }
    env->DeleteLocalRef(build);
  }
};

REGISTER_ZYGISK_MODULE(JxSpoof)
REGISTER_ZYGISK_COMPANION(companion)
