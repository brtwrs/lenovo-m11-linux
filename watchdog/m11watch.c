// m11watch: persistent kernel log + userspace watchdog for a tablet in Linux mode.
//
// The kernel's own watchdog only resets the SoC when a CPU stops. When userspace hangs (storage, memory, compositor)
// the CPUs keep kicking it and the tablet stays frozen for ever. This program covers that gap:
//  * copies /dev/kmsg to DIR/kern.log (noise filtered, rate limited, synced every 10 s, rotated), plus a status line
//    per minute, and saves the previous boot's console-ramoops at start;
//  * every 30 s: can we still start a program and write a file, and do sway and the app still use CPU time?
//    If one of those fails for LIMIT seconds: blocked-task dump, then a panic. That fills pstore and reboots warm,
//    which also skips the power-off charging mode.
// Guards: armed 10 minutes after start, and at most one forced reboot per hour.
// Usage: m11watch DIR [LIMIT_SECONDS [ARM_AFTER_SECONDS]]      Build: gcc -O2 -static -pthread -o m11watch m11watch.c
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MIN_BETWEEN 3600
#define MAXLOG (4 * 1024 * 1024)
static const char *dir;
static int limit = 300, arm_after = 600, logfd = -1;
static volatile long ok_exec, ok_ui;           // monotonic seconds of the last success
static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
static const char *NOISE[] = {"[wlan]", "MTK-BT", "BTIF", "mt65xx_led", "auxadc", "Thermal/", "[PWM]", "audit(",
  "STP-PSM", "HIF-SDIO", "battery_get", "watchdog", "[wdk-", "android time", "ftmp(", "libprocessgroup",
  "init: ", "[name:spm&]", "gauge", "FGADC", "mt_check_cable", "charger",
  "conn2ap_btif", "asicFillCmd", "rtnl_lock", "wmt_lib_ps", "disp_pwm", "mtk_leds_drv", "sgm4154x_get", 0};

static long now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec; }
static void path(char *b, size_t n, const char *f) { snprintf(b, n, "%s/%s", dir, f); }

static void openlog_(void) {
  char a[256], b[256];
  for (int i = 2; i >= 0; i--) {
    char s[32]; snprintf(s, sizeof s, i ? "kern.log.%d" : "kern.log", i); path(a, sizeof a, s);
    snprintf(s, sizeof s, "kern.log.%d", i + 1); path(b, sizeof b, s);
    struct stat st; if (i == 0 && (stat(a, &st) || st.st_size < MAXLOG)) break;
    if (i == 0 || logfd >= 0) rename(a, b);
  }
  if (logfd >= 0) close(logfd);
  path(a, sizeof a, "kern.log"); logfd = open(a, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
}
static void put(const char *fmt, ...) {
  char m[1200], l[1300], ts[32]; va_list v; va_start(v, fmt); vsnprintf(m, sizeof m, fmt, v); va_end(v);
  time_t t = time(0); struct tm tm; localtime_r(&t, &tm); strftime(ts, sizeof ts, "%d %H:%M:%S", &tm);
  int n = snprintf(l, sizeof l, "%s %s\n", ts, m);
  pthread_mutex_lock(&lk); if (logfd >= 0 && write(logfd, l, n) < 0) {} pthread_mutex_unlock(&lk);
}
static int rd(const char *p, char *b, int n) {
  int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) { *b = 0; return -1; }
  int r = read(f, b, n - 1); close(f); b[r > 0 ? r : 0] = 0; return r;
}
static void wr(const char *p, const char *s) { int f = open(p, O_WRONLY | O_CLOEXEC); if (f >= 0) { if (write(f, s, strlen(s)) < 0) {} close(f); } }

static void *kmsg(void *x) {
  int f = open("/dev/kmsg", O_RDONLY | O_CLOEXEC); if (f < 0) { put("cannot open /dev/kmsg"); return 0; }
  char b[8300]; long win = 0, sync_ = 0; int cnt = 0, drop = 0;
  for (;;) {
    struct pollfd p = {f, POLLIN, 0}; int r = poll(&p, 1, 5000); long t = now();
    if (t - sync_ >= 10) { fdatasync(logfd); sync_ = t; struct stat st;
      if (!fstat(logfd, &st) && st.st_size > MAXLOG) { pthread_mutex_lock(&lk); openlog_(); pthread_mutex_unlock(&lk); } }
    if (t - win >= 10) { if (drop) put("(%d kernel lines dropped)", drop); win = t; cnt = drop = 0; }
    if (r <= 0) continue;
    r = read(f, b, sizeof b - 1); if (r <= 0) { if (errno == EPIPE) continue; usleep(200000); continue; }
    b[r] = 0; char *m = strchr(b, ';'); if (!m) continue;
    m++; char *e = strchr(m, '\n'); if (e) *e = 0;
    int skip = 0; for (int i = 0; NOISE[i]; i++) if (strstr(m, NOISE[i])) { skip = 1; break; }
    if (skip) continue;
    if (++cnt > 150) { drop++; continue; }
    unsigned pr = 0; unsigned long long sq, us = 0; sscanf(b, "%u,%llu,%llu", &pr, &sq, &us);
    put("K%u [%llu.%03llu] %.1000s", pr & 7, us / 1000000, us / 1000 % 1000, m);
  }
}

// Resident + swapped memory (MB) of all processes with this name.
static long rss(const char *name) {
  DIR *d = opendir("/proc"); struct dirent *e; long s = 0; if (!d) return -1;
  while ((e = readdir(d))) {
    if (!isdigit((unsigned char)e->d_name[0])) continue;
    char p[300], b[2048], n[64] = "", *q; snprintf(p, sizeof p, "/proc/%s/status", e->d_name); if (rd(p, b, sizeof b) <= 0) continue;
    if (sscanf(b, "Name: %63s", n) != 1 || strcmp(n, name)) continue;
    if ((q = strstr(b, "VmRSS:"))) s += atol(q + 6); if ((q = strstr(b, "VmSwap:"))) s += atol(q + 7);
  }
  closedir(d); return s / 1024;
}
// One line per 10 minutes in mem.log (about 15 KB a day, never rotated below 4 MB): shows slow leaks over weeks.
static void memlog(void) {
  char m[4096], f[256], ts[32], l[512]; if (rd("/proc/meminfo", m, sizeof m) <= 0) return;
  const char *k[] = {"MemAvailable:", "SwapFree:", "Slab:", "Shmem:"}; long v[4] = {0}; char *q;
  for (int i = 0; i < 4; i++) if ((q = strstr(m, k[i]))) v[i] = atol(q + strlen(k[i])) / 1024;
  time_t t = time(0); struct tm tm; localtime_r(&t, &tm); strftime(ts, sizeof ts, "%F %H:%M", &tm);
  int n = snprintf(l, sizeof l, "%s up=%ldmin avail=%ld swapfree=%ld slab=%ld shmem=%ld sway=%ld app=%ld audio=%ld camera=%ld speaker=%ld\n",
    ts, now() / 60, v[0], v[1], v[2], v[3], rss("sway"), rss("venster-bin"), rss("audioserver"), rss("cameraserver"), rss("sendspin"));
  path(f, sizeof f, "mem.log"); struct stat st; char o[256]; path(o, sizeof o, "mem.log.1"); if (!stat(f, &st) && st.st_size > MAXLOG) rename(f, o);
  int d = open(f, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600); if (d >= 0) { if (write(d, l, n) < 0) {} fdatasync(d); close(d); }
}

// CPU ticks of all processes with this name; -1 = not running.
static long ticks(const char *name, char *state) {
  DIR *d = opendir("/proc"); struct dirent *e; long s = -1; if (!d) return -1;
  while ((e = readdir(d))) {
    if (!isdigit((unsigned char)e->d_name[0])) continue;
    char p[300], b[512]; snprintf(p, sizeof p, "/proc/%s/stat", e->d_name); if (rd(p, b, sizeof b) <= 0) continue;
    char *o = strchr(b, '('), *c = strrchr(b, ')'); if (!o || !c) continue; *c = 0;
    if (strcmp(o + 1, name)) continue;
    unsigned long u, k; char st;
    if (sscanf(c + 2, "%c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &st, &u, &k) == 3) { s = (s < 0 ? 0 : s) + u + k; *state = st; }
  }
  closedir(d); return s;
}

static void *check_exec(void *x) {
  char f[256]; path(f, sizeof f, "alive");
  for (;; sleep(30)) {
    pid_t p = fork();
    if (p == 0) { int d = open(f, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (d < 0 || write(d, "1", 1) != 1 || fsync(d)) _exit(1);
      execl("/system/bin/sh", "sh", "-c", ":", (char *)0); _exit(1); }
    if (p < 0) continue;
    int st; if (waitpid(p, &st, 0) == p && WIFEXITED(st) && !WEXITSTATUS(st)) ok_exec = now();
  }
}
static void *check_ui(void *x) {
  long a = -1, b = -1; int n = 0;
  for (;; sleep(30)) {
    char sa = '-', sb = '-'; long t1 = ticks("sway", &sa), t2 = ticks("venster-bin", &sb);
    // Not running is not a hang (deploy, restart loop); both must make progress when they do run.
    if ((t1 < 0 || t1 != a) && (t2 < 0 || t2 != b)) ok_ui = now();
    if (n % 20 == 0) memlog();
    if (n++ % 2 == 0) {
      char m[2048], l[64], w[32], c[32]; long av = 0, sf = 0; rd("/proc/meminfo", m, sizeof m); char *q;
      if ((q = strstr(m, "MemAvailable:"))) av = atol(q + 13); if ((q = strstr(m, "SwapFree:"))) sf = atol(q + 9);
      rd("/proc/loadavg", l, sizeof l); l[strcspn(l, "\n")] = 0;
      rd("/sys/class/net/wlan0/operstate", w, sizeof w); w[strcspn(w, "\n")] = 0;
      rd("/sys/class/power_supply/battery/capacity", c, sizeof c); c[strcspn(c, "\n")] = 0;
      put("S mem=%ldM swapfree=%ldM load=%s wlan=%s batt=%s sway=%c+%ld app=%c+%ld exec_age=%ld", av / 1024, sf / 1024, l, w, c,
          sa, a < 0 ? 0 : t1 - a, sb, b < 0 ? 0 : t2 - b, now() - ok_exec);
    }
    a = t1; b = t2;
  }
  return 0;
}
static void save_pstore(void) {
  char a[256], b[256];
  for (int i = 4; i >= 0; i--) { char s[32]; snprintf(s, sizeof s, "pstore.%d", i); path(a, sizeof a, s); snprintf(s, sizeof s, "pstore.%d", i + 1); path(b, sizeof b, s); rename(a, b); }
  path(a, sizeof a, "pstore.0"); int o = open(a, O_WRONLY | O_CREAT | O_TRUNC, 0600), r;
  int i = open("/sys/fs/pstore/console-ramoops-0", O_RDONLY); char buf[65536];
  if (i >= 0) while ((r = read(i, buf, sizeof buf)) > 0) if (write(o, buf, r) < 0) break;
  if (i >= 0) close(i); fsync(o); close(o);
}

int main(int c, char **v) {
  if (c < 2) return 2;
  dir = v[1]; if (c > 2) limit = atoi(v[2]);
  if (c > 3) arm_after = atoi(v[3]);
  char lock[256]; path(lock, sizeof lock, "m11watch.lock"); int lf = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (lf < 0 || lockf(lf, F_TLOCK, 0)) { fprintf(stderr, "already running\n"); return 1; }
  if (!getenv("TZ")) setenv("TZ", "UTC0", 1);
  tzset(); openlog_();
  struct stat st; char u[64]; rd("/proc/uptime", u, sizeof u);
  if (atof(u) < 300) save_pstore();
  wr("/proc/self/oom_score_adj", "-1000");
  ok_exec = ok_ui = now();
  char last[256]; path(last, sizeof last, "forced-reboot");
  put("=== m11watch started, uptime %.0f s, limit %d s", atof(u), limit);
  mlockall(MCL_CURRENT | MCL_FUTURE);
  pthread_t t; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 * 1024);
  pthread_create(&t, &at, kmsg, 0); pthread_create(&t, &at, check_exec, 0); pthread_create(&t, &at, check_ui, 0);
  struct sched_param sp = {.sched_priority = 20}; sched_setscheduler(0, SCHED_FIFO, &sp);   // main thread only
  long start = now(); int told = 0;
  // Read once now: at the moment it matters, the storage may be what hangs.
  time_t prev = stat(last, &st) ? 0 : st.st_mtime;
  for (;; sleep(5)) {
    long n = now(), ae = n - ok_exec, au = n - ok_ui;
    if (ae < limit && au < limit) { told = 0; continue; }
    if (n - start < arm_after || (prev && time(0) - prev < MIN_BETWEEN)) {
      if (!told++) { char m[160]; snprintf(m, sizeof m, "m11watch: hang (exec %ld s, ui %ld s) but not armed", ae, au); wr("/dev/kmsg", m); }
      continue;
    }
    char m[160]; snprintf(m, sizeof m, "m11watch: HANG exec %ld s, ui %ld s -> forced reboot", ae, au); wr("/dev/kmsg", m);
    pid_t p = fork(); if (p == 0) { int d = open(last, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (d >= 0) { if (write(d, m, strlen(m)) < 0) {} fsync(d); } _exit(0); }
    wr("/proc/sysrq-trigger", "w"); wr("/proc/sysrq-trigger", "m"); sleep(12);   // let the log reach the disk if it can
    wr("/proc/sysrq-trigger", "c"); sleep(10); wr("/proc/sysrq-trigger", "b"); sleep(30);
  }
}
