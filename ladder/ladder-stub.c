/* Stub voor MediaTek's libladder.so (backtraces voor de SW-watchdog van de hwcomposer).
 * De echte gebruikt Android 13's libunwindstack, en die crasht (SIGBUS) onder de bionic van Halium in libhybris.
 * Alleen voor processen via libhybris (/opt/hybris/android/lib64 komt eerst); Android zelf houdt de echte. */
int UnwindCurProcessBT(void *s) { (void)s; return 0; }
int UnwindCurProcessBT_Vector(void *v) { (void)v; return 0; }
int UnwindCurThreadBT(void *s) { (void)s; return 0; }
int UnwindThreadBT(int pid, int tid, void *s) { (void)pid; (void)tid; (void)s; return 0; }
