/*
 * ev3_init.c — PID 1 early init and supervisor for the LEGO EV3 brick
 *
 * Responsibilities
 * ----------------
 *   - Mount the core pseudo-filesystems (/proc, /sys, /dev, ...) and BOOTFS.
 *   - Unbind the virtual text console so /dev/fb0 is free for the splash
 *     and the GUI.
 *   - Parse /media/bootfs/EV3BOOT.INI for MENU, DEBUG and WATCHDOG.
 *   - Start the menu first, then /etc/init.d/S##* services grouped by SysV
 *     priority, at most MAX_PARALLEL at a time.
 *   - Reap *every* orphaned child (PID 1 duty, including daemons and
 *     re-parented grandchildren) and supervise the GUI menu process.
 *   - Handle SIGINT/SIGTERM (reboot) and SIGUSR1/SIGUSR2/SIGPWR (poweroff).
 *   - Perform a clean, ordered shutdown: stop children, dump dmesg,
 *     unmount BOOTFS, call reboot().
 *
 * Design notes
 * ------------
 *   - Signal handlers are async-signal-safe: they only flip a volatile flag.
 *   - All blocking waits use waitpid(-1, ...) so that every child is reaped,
 *     not just the ones we explicitly track.
 *   - Boot logs are written simultaneously to /tmp/logfile (volatile, always
 *     available) and /media/bootfs/boot.log (persistent, when BOOTFS is up).
 *     Because both FDs are opened with O_APPEND, writes from forked children
 *     remain atomic and do not clobber each other.
 *   - Log timestamps are taken from CLOCK_MONOTONIC relative to init start,
 *     which gives useful "seconds since init" figures for boot analysis.
 */

#define _GNU_SOURCE

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/klog.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "lcd.h"
#include "update.h"
#include "bricked_anim.h"
#include "ev3led.h"
#include "ev3/c_api.h"

/* ------------------------------------------------------------------ */
/* Configuration                                                       */
/* ------------------------------------------------------------------ */

#define BOOTFS_SRC        "/dev/mmcblk0p1"
#define BOOTFS_MNT        "/media/bootfs"
#define BOOT_INI_PATH     "/media/bootfs/EV3BOOT.INI"
#define LOG_LOCAL         "/tmp/logfile"
#define LOG_SD            "/media/bootfs/boot.log"
#define LOG_DMESG_BOOT    "/media/bootfs/dmesg_boot.log"
#define LOG_DMESG_FINAL   "/media/bootfs/dmesg.log"
#define INIT_DIR          "/etc/init.d"
#define DEFAULT_MENU_BIN  "/usr/bin/ev3menu"
#define START_MENU_SCRIPT "/home/root/bricked/bin/startmenu" /* the same through a shell */
#define MENU_EXIT_FLAG    "/var/run/menuexit"
#define BOOT_LOCK_FLAG    "/var/run/bootlock_done"
#define BOOT_ANIM_LOCK    "/var/run/boot_anim.lock" /* the splash draws, the menu waits */
#define MENU_READY        "/var/run/menu_ready"
#define BOOT_PROGRESS     "/var/run/boot_progress"  /* the menu is loaded */
#define BOOT_TIMES        "/var/run/boot_times"     /* also written by the menu */

#define MENU_HEARTBEAT    "/var/run/menu_heartbeat"

/* The menu rewrites MENU_HEARTBEAT every second; see menu_watchdog_thread. */
#define WATCHDOG_TIMEOUT_S 60

#define MAX_PARALLEL      2
#define MAX_SERVICES      64

/* Shutdown timing. EV3 services (D-Bus, udev, JVM) need time to flush. */
#define SHUTDOWN_GRACE_MS 3000
#define SHUTDOWN_KILL_MS   500

/* A service that does not end is killed, the rest of the start goes on. */
#define SERVICE_TIMEOUT_S   20

/* ------------------------------------------------------------------ */
/* Logging                                                             */
/* ------------------------------------------------------------------ */

typedef enum {
    LOG_LEVEL_DEBUG,
    LOG_LEVEL_INFO,
    LOG_LEVEL_WARN,
    LOG_LEVEL_ERROR,
} log_level_t;

static int g_local_log_fd = -1;
static int g_sd_log_fd = -1;
static int g_verbose = 1; /* toggled from DEBUG= in EV3BOOT.INI */
static log_level_t g_log_min = LOG_LEVEL_DEBUG; /* from LOG= / DEBUG= */
static struct timespec g_start_time;

static const char *log_level_tag(log_level_t lvl) {
    switch (lvl) {
        case LOG_LEVEL_DEBUG: return "DEBUG";
        case LOG_LEVEL_INFO: return "INFO ";
        case LOG_LEVEL_WARN: return "WARN ";
        case LOG_LEVEL_ERROR: return "ERROR";
    }
    return "?????";
}

static void log_emit(log_level_t lvl, const char *fmt, va_list ap) {
    if (lvl < g_log_min)
        return;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double elapsed = (now.tv_sec - g_start_time.tv_sec)
                     + (now.tv_nsec - g_start_time.tv_nsec) / 1e9;

    char buf[1024];
    int prefix = snprintf(buf, sizeof(buf), "[%8.3f] [%s] ",
                          elapsed, log_level_tag(lvl));
    if (prefix < 0)
        return;

    int body = vsnprintf(buf + prefix, sizeof(buf) - (size_t) prefix, fmt, ap);
    if (body < 0)
        return;

    int total = prefix + body;
    if (total >= (int) sizeof(buf))
        total = (int) sizeof(buf) - 1;

    /* Always terminate with a newline so concurrent writers do not merge. */
    if (total > 0 && buf[total - 1] != '\n') {
        if (total < (int) sizeof(buf) - 1)
            buf[total++] = '\n';
        else
            buf[total - 1] = '\n';
    }

    write(STDOUT_FILENO, buf, (size_t) total);
    if (g_local_log_fd >= 0)
        write(g_local_log_fd, buf, (size_t) total);
    if (g_sd_log_fd >= 0)
        write(g_sd_log_fd, buf, (size_t) total); /* Buffered write: synced periodically by klog_dumper_thread */
}

static void log_debug(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_emit(LOG_LEVEL_DEBUG, fmt, ap);
    va_end(ap);
}

static void log_info(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_emit(LOG_LEVEL_INFO, fmt, ap);
    va_end(ap);
}

static void log_warn(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_emit(LOG_LEVEL_WARN, fmt, ap);
    va_end(ap);
}

static void log_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_emit(LOG_LEVEL_ERROR, fmt, ap);
    va_end(ap);
}

/* Remembers when a part of the start was done, in seconds since the start of the kernel. */
static void boot_mark(const char *what) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    char line[64];
    int n = snprintf(line, sizeof(line), "%6.2f s  %s\n", now.tv_sec + now.tv_nsec / 1e9, what);
    int fd = open(BOOT_TIMES, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    if (write(fd, line, (size_t) n) < 0) {
        /* best effort */
    }
    close(fd);
}

/* Copies the times to boot.log, there they are always, at any level of LOG=. */
static void log_boot_times(void) {
    char text[512];
    int fd = open(BOOT_TIMES, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    ssize_t n = read(fd, text, sizeof(text));
    close(fd);
    if (n > 0 && g_sd_log_fd >= 0 && write(g_sd_log_fd, text, (size_t) n) < 0)
        log_warn("write(%s) failed: %s", LOG_SD, strerror(errno));
}

/* Render a wait() status word as a short human-readable string.
 * Not thread-safe; only called from the main thread. */
static const char *status_str(int status) {
    static char buf[96];
    if (WIFEXITED(status)) {
        snprintf(buf, sizeof(buf), "exit=%d", WEXITSTATUS(status));
    } else if (WIFSIGNALED(status)) {
        int sig = WTERMSIG(status);
        snprintf(buf, sizeof(buf), "signal=%d (%s)", sig, strsignal(sig));
    } else {
        snprintf(buf, sizeof(buf), "status=0x%x", status);
    }
    return buf;
}

/* ------------------------------------------------------------------ */
/* Signal handling (async-signal-safe)                                 */
/* ------------------------------------------------------------------ */

static volatile sig_atomic_t g_poweroff_requested = 0;
static volatile sig_atomic_t g_reboot_requested = 0;

static bool shutdown_requested(void) {
    return g_poweroff_requested || g_reboot_requested;
}

static void signal_handler(int sig) {
    switch (sig) {
        case SIGUSR1:
        case SIGUSR2:
        case SIGPWR: /* BusyBox poweroff compatibility */
            g_poweroff_requested = 1;
            break;
        case SIGINT:
        case SIGTERM:
            g_reboot_requested = 1;
            break;
        default:
            break;
    }
}

static void install_signal_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = signal_handler;
    sigemptyset(&sa.sa_mask);
    /* No SA_RESTART: we want blocking waits (waitpid, pause) to return
     * EINTR so the main loop can react to the shutdown request promptly. */
    sa.sa_flags = 0;

    static const int sigs[] = {SIGUSR1, SIGUSR2, SIGPWR, SIGINT, SIGTERM};
    for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) {
        if (sigaction(sigs[i], &sa, NULL) < 0) {
            log_warn("sigaction(%d) failed: %s", sigs[i], strerror(errno));
        }
    }
}

/* ------------------------------------------------------------------ */
/* Filesystem helpers                                                  */
/* ------------------------------------------------------------------ */

static void ensure_dir(const char *path, mode_t mode) {
    if (mkdir(path, mode) < 0 && errno != EEXIST) {
        log_warn("mkdir(%s) failed: %s", path, strerror(errno));
    }
}

static void mount_fs(const char *src, const char *tgt, const char *fstype,
                     unsigned long flags) {
    if (mount(src, tgt, fstype, flags, NULL) < 0 && errno != EBUSY) {
        log_warn("mount(%s -> %s) failed: %s", src, tgt, strerror(errno));
    }
}

static void unmount_or_detach(const char *path) {
    if (umount(path) == 0)
        return;
    log_warn("umount(%s) failed: %s; trying lazy detach",
             path, strerror(errno));
    if (umount2(path, MNT_DETACH) < 0) {
        log_warn("umount2(%s, MNT_DETACH) failed: %s", path, strerror(errno));
    }
}

/* ------------------------------------------------------------------ */
/* Early boot: mount core filesystems and prepare /dev                 */
/* ------------------------------------------------------------------ */

static void early_mounts(void) {
    log_info("Mounting pseudo-filesystems");

    ensure_dir("/proc", 0755);
    mount_fs("proc", "/proc", "proc", 0);

    ensure_dir("/sys", 0755);
    mount_fs("sysfs", "/sys", "sysfs", 0);

    ensure_dir("/dev", 0755);
    mount_fs("devtmpfs", "/dev", "devtmpfs", 0);

    ensure_dir("/dev/pts", 0755);
    mount_fs("devpts", "/dev/pts", "devpts", 0);

    ensure_dir("/dev/shm", 0755);
    mount_fs("tmpfs", "/dev/shm", "tmpfs", 0);

    ensure_dir("/media", 0755);
    ensure_dir(BOOTFS_MNT, 0755);
    if (mount(BOOTFS_SRC, BOOTFS_MNT, "vfat", MS_NOATIME, "errors=continue") < 0 && errno != EBUSY) {
        log_warn("mount(%s -> %s) failed: %s; trying default mount",
                 BOOTFS_SRC, BOOTFS_MNT, strerror(errno));
        mount_fs(BOOTFS_SRC, BOOTFS_MNT, "vfat", MS_NOATIME);
    }

    ensure_dir("/tmp", 01777);
    ensure_dir("/run", 0755);
    /* Mount tmpfs on /run for modern runtime state */
    if (mount("tmpfs", "/run", "tmpfs", MS_NOSUID | MS_NODEV, "mode=0755") < 0 && errno != EBUSY) {
        log_warn("mount(tmpfs -> /run) failed: %s", strerror(errno));
    }
    ensure_dir("/run/dbus", 0755);
    ensure_dir("/var", 0755);
    /* Guarantee /var/run points cleanly to /run (replace directory with symlink if needed) */
    struct stat st;
    if (lstat("/var/run", &st) == 0 && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode)) {
        rmdir("/var/run");
    }
    if (symlink("/run", "/var/run") < 0 && errno != EEXIST) {
        log_warn("symlink(/run -> /var/run) failed: %s", strerror(errno));
    }
}

/* An arrow into a box and a bar below it */
static void show_update(int done, int all) {
    lcd_clear();
    lcd_fill_rect(85, 28, 8, 26, 1);
    for (int i = 0; i < 14; i++)
        lcd_fill_rect(75 + i, 54 + i, 28 - 2 * i, 1, 1);
    lcd_fill_rect(65, 62, 3, 16, 1);
    lcd_fill_rect(110, 62, 3, 16, 1);
    lcd_fill_rect(65, 76, 48, 3, 1);
    lcd_fill_rect(28, 94, 122, 10, 1);
    lcd_fill_rect(29, 95, 120, 8, 0);
    lcd_fill_rect(31, 97, all > 0 ? 116 * done / all : 0, 4, 1);
    lcd_flush();
}

/* Before anything else runs, so no file is in use. */
static void install_update(void) {
    if (access("/.update/state", F_OK) != 0)
        return;
    const bool display = lcd_open() == 0;
    ev3_led_heartbeat(LED_ORANGE);
    const enum update_result result = update_at_boot("", BOOTFS_MNT, display ? show_update : NULL);
    if (display)
        lcd_close();
    if (result == UPDATE_NONE)
        return;
    log_info("The system was updated");
    sync();
    if (result == UPDATE_REBOOT) {
        unmount_or_detach(BOOTFS_MNT);
        reboot(RB_AUTOBOOT);
    }
    execl("/sbin/init", "init", NULL); /* the new one */
    log_error("exec(/sbin/init) failed: %s", strerror(errno));
}

/* The SD card is the slowest part, so it reads the menu while PID 1 does other things. */
static void preload_menu(void) {
    int fd = open(DEFAULT_MENU_BIN, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    posix_fadvise(fd, 0, 0, POSIX_FADV_WILLNEED);
    close(fd);
}

static void release_console(void) {
    /* Unbind virtual text consoles so kernel printk does not overwrite the
     * splash / GUI while they are drawing. */
    static const char *binds[] = {
        "/sys/class/vtconsole/vtcon0/bind",
        "/sys/class/vtconsole/vtcon1/bind",
    };
    for (size_t i = 0; i < sizeof(binds) / sizeof(binds[0]); i++) {
        int fd = open(binds[i], O_WRONLY);
        if (fd < 0)
            continue;
        if (write(fd, "0", 1) < 0) {
            log_debug("write(%s, \"0\") failed: %s", binds[i], strerror(errno));
        }
        close(fd);
    }
}

static void prepare_dev_nodes(void) {
    /* Kernels without devtmpfs leave /dev empty; create the nodes the
     * splash and GUI rely on, with permissive modes. */
    ensure_dir("/dev/input", 0777);
    chmod("/dev/input", 0777);

    struct {
        const char *path;
        dev_t dev;
    } nodes[] = {
        {"/dev/input/event0", makedev(13, 64)},
        {"/dev/input/event1", makedev(13, 65)},
        {"/dev/fb0", makedev(29, 0)},
    };
    for (size_t i = 0; i < sizeof(nodes) / sizeof(nodes[0]); i++) {
        if (access(nodes[i].path, F_OK) != 0) {
            if (mknod(nodes[i].path, S_IFCHR | 0666, nodes[i].dev) < 0 &&
                errno != EEXIST) {
                log_warn("mknod(%s) failed: %s",
                         nodes[i].path, strerror(errno));
                continue;
            }
        }
        if (chmod(nodes[i].path, 0666) < 0) {
            log_warn("chmod(%s) failed: %s",
                     nodes[i].path, strerror(errno));
        }
    }
    /* The splash or the menu switches the display on. It takes 0.3 s, so PID 1 does not wait for it. */
}

static void open_logs(void) {
    /* Volatile log — always available, survives a BOOTFS unmount. */
    g_local_log_fd = open(LOG_LOCAL,
                          O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
    if (g_local_log_fd < 0) {
        log_warn("Cannot open %s: %s", LOG_LOCAL, strerror(errno));
    }

    /* Persistent log — truncated once per boot, then appended to.
     * O_TRUNC at open + O_APPEND at write keeps forked children from
     * clobbering each other. If BOOTFS is not mounted we silently skip. */
    if (access(BOOTFS_MNT, F_OK) == 0) {
        g_sd_log_fd = open(LOG_SD,
                           O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
        if (g_sd_log_fd < 0) {
            log_warn("Cannot open %s: %s", LOG_SD, strerror(errno));
        }
    }
}

static void sync_logs(void) {
    if (g_local_log_fd >= 0)
        fdatasync(g_local_log_fd);
    if (g_sd_log_fd >= 0)
        fdatasync(g_sd_log_fd);
}

/* ------------------------------------------------------------------ */
/* EV3BOOT.INI parsing                                                 */
/* ------------------------------------------------------------------ */

static char g_cfg_menu[256] = DEFAULT_MENU_BIN;
static int g_cfg_debug = 1;
static int g_cfg_watchdog = 0;
static int g_cfg_bootani = 0;
static int g_cfg_shutdownani = 0;
static log_level_t g_cfg_log = LOG_LEVEL_INFO;
static char g_cfg_jvm_mem[128] = "";
static char g_cfg_jvm_opts[256] = "";

static char *trim(char *s) {
    while (isspace((unsigned char) *s))
        s++;
    if (!*s)
        return s;
    char *end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char) *end))
        end--;
    end[1] = '\0';
    return s;
}

static void parse_log_level(const char *val) {
    if (!strcasecmp(val, "quiet"))
        g_cfg_log = LOG_LEVEL_ERROR;
    else if (!strcasecmp(val, "prod"))
        g_cfg_log = LOG_LEVEL_WARN;
    else if (!strcasecmp(val, "info"))
        g_cfg_log = LOG_LEVEL_INFO;
    else if (!strcasecmp(val, "debug") || !strcasecmp(val, "trace"))
        g_cfg_log = LOG_LEVEL_DEBUG;
    else
        log_warn("Config: unknown LOG level '%s'", val);
}

/* Relative paths are relative to the FAT partition. jrun prepends
 * EXTRA_CLASSPATH to the system classpath. */
static void apply_classes_jar(const char *val) {
    char path[512];
    if (!*val)
        return;
    snprintf(path, sizeof(path), "%s%s",
             *val == '/' ? "" : BOOTFS_MNT "/", val);
    if (access(path, R_OK) != 0) {
        log_warn("Config: CLASSES_JAR %s not readable, ignored", path);
        return;
    }
    setenv("EXTRA_CLASSPATH", path, 1);
    log_info("Config: CLASSES_JAR=%s", path);
}

static void load_boot_ini(void) {
    FILE *f = fopen(BOOT_INI_PATH, "r");
    if (!f) {
        log_info("No %s; using defaults (MENU=%s)",
                 BOOT_INI_PATH, g_cfg_menu);
        return;
    }

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char *p = trim(line);
        if (*p == '\0' || *p == '#' || *p == ';' || *p == '[')
            continue;

        char *eq = strchr(p, '=');
        if (!eq)
            continue;
        *eq = '\0';
        char *key = trim(p);
        char *val = trim(eq + 1);

        if (!strcasecmp(key, "MENU")) {
            snprintf(g_cfg_menu, sizeof(g_cfg_menu), "%s", val);
            log_info("Config: MENU=%s", g_cfg_menu);
        } else if (!strcasecmp(key, "DEBUG")) {
            g_cfg_debug = atoi(val);
        } else if (!strcasecmp(key, "LOG")) {
            parse_log_level(val);
        } else if (!strcasecmp(key, "CLASSES_JAR")) {
            apply_classes_jar(val);
        } else if (!strcasecmp(key, "WATCHDOG")) {
            g_cfg_watchdog = atoi(val);
        } else if (!strcasecmp(key, "BOOTANI")) {
            g_cfg_bootani = atoi(val);
        } else if (!strcasecmp(key, "SHUTDOWNANI")) {
            g_cfg_shutdownani = atoi(val);
        } else if (!strcasecmp(key, "JVM_MEMORY")) {
            snprintf(g_cfg_jvm_mem, sizeof(g_cfg_jvm_mem), "%s", val);
        } else if (!strcasecmp(key, "JVM_OPTS")) {
            snprintf(g_cfg_jvm_opts, sizeof(g_cfg_jvm_opts), "%s", val);
        } else {
            log_debug("Ignoring unknown EV3BOOT.INI key '%s'", key);
        }
    }
    fclose(f);

    g_verbose = g_cfg_debug ? 1 : 0;
    g_log_min = g_cfg_debug ? LOG_LEVEL_DEBUG : g_cfg_log;
    log_info("Config: DEBUG=%d WATCHDOG=%d BOOTANI=%d SHUTDOWNANI=%d", g_cfg_debug, g_cfg_watchdog, g_cfg_bootani,
             g_cfg_shutdownani);
    char extra_jvm[512] = "";
    if (g_cfg_jvm_mem[0] && g_cfg_jvm_opts[0]) {
        snprintf(extra_jvm, sizeof(extra_jvm), "%s %s", g_cfg_jvm_mem, g_cfg_jvm_opts);
    } else if (g_cfg_jvm_mem[0]) {
        snprintf(extra_jvm, sizeof(extra_jvm), "%s", g_cfg_jvm_mem);
    } else if (g_cfg_jvm_opts[0]) {
        snprintf(extra_jvm, sizeof(extra_jvm), "%s", g_cfg_jvm_opts);
    }
    if (extra_jvm[0]) {
        setenv("EXTRA_JVM_OPTS", extra_jvm, 1);
        log_info("Config: EXTRA_JVM_OPTS='%s'", extra_jvm);
    }
}

/* ------------------------------------------------------------------ */
/* dmesg dumping                                                       */
/* ------------------------------------------------------------------ */

static void dump_dmesg_to(const char *path) {
    if (access(BOOTFS_MNT, F_OK) != 0)
        return;

    int len = klogctl(10, NULL, 0); /* SYSLOG_ACTION_SIZE_BUFFER */
    if (len <= 0)
        len = 512 * 1024;
    len += 4096; /* margin: the ring may grow */

    char *buf = malloc((size_t) len + 1);
    if (!buf) {
        log_warn("dump_dmesg: out of memory");
        return;
    }

    int n = klogctl(3, buf, len); /* SYSLOG_ACTION_READ_ALL */
    if (n > 0) {
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            if (write(fd, buf, (size_t) n) < 0) {
                log_warn("write(%s) failed: %s", path, strerror(errno));
            }
            fsync(fd);
            close(fd);
        } else {
            log_warn("open(%s) failed: %s", path, strerror(errno));
        }
    }
    free(buf);
}

static void *klog_dumper_thread(void *arg) {
    (void) arg;
    for (;;) {
        sleep(60);
        if (g_verbose) { /* otherwise the SD card is spared */
            dump_dmesg_to(LOG_DMESG_FINAL);
            sync_logs();
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Battery Supervisor (Chemistry-aware Critical Shutdown)            */
/* ------------------------------------------------------------------ */

static void *battery_supervisor_thread(void *arg) {
    (void) arg;
    int low_count = 0;
    bool is_liion = ev3_c_battery_is_rechargeable();

    /* Below 3.05 V a Li-ion cell is damaged (two of them are in the battery of LEGO),
     * below 0.9 V for one AA cell (six of them) the brick switches itself off. */
    int32_t crit_mv = is_liion ? 6100 : 5400;

    log_info("Battery: %s, shutdown below %d mV", is_liion ? "Li-ion" : "AA cells", crit_mv);

    for (;;) {
        sleep(3);
        int32_t mv = ev3_c_battery_get_voltage_mv();
        if (mv <= 0) continue; /* Invalid reading or initializing */

        if (mv < crit_mv) {
            low_count++;
            log_warn("Battery LOW: %d mV (attempt %d/3 below critical %d mV)", mv, low_count, crit_mv);

            /* Require 3 consecutive low readings to filter motor transient voltage drops */
            if (low_count >= 3) {
                log_error("CRITICAL BATTERY (%d mV)! Initiating emergency safe shutdown to protect cells/hardware.", mv);
                ev3_c_sound_play_tone(440, 200, 100);
                usleep(100000);
                ev3_c_sound_play_tone(330, 400, 100);
                /* The main thread does the shutdown, so that it does not start the menu again.
                 * The signal is repeated, it could come just before its waitpid(). */
                for (;;) {
                    kill(getpid(), SIGUSR1);
                    sleep(1);
                }
            }
        } else {
            if (low_count > 0) {
                log_info("Battery recovered: %d mV", mv);
            }
            low_count = 0;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Child-process management                                            */
/* ------------------------------------------------------------------ */

/*
 * Reap all children that have already exited, up to a timeout.
 * Returns the number of children reaped. A timeout of 0 performs a
 * single non-blocking pass.
 */
static unsigned int reap_children(unsigned int timeout_ms) {
    unsigned int reaped = 0;
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);

    for (;;) {
        int status;
        pid_t w = waitpid(-1, &status, WNOHANG);

        if (w > 0) {
            reaped++;
            log_debug("Reaped child pid=%d (%s)", w, status_str(status));
            continue;
        }
        if (w < 0) {
            if (errno == EINTR)
                continue;
            /* ECHILD — no children left. */
            return reaped;
        }

        /* w == 0: children exist but none have exited yet. */
        if (timeout_ms == 0)
            return reaped;

        clock_gettime(CLOCK_MONOTONIC, &now);
        unsigned int elapsed_ms =
                (unsigned int) ((now.tv_sec - start.tv_sec) * 1000 +
                                (now.tv_nsec - start.tv_nsec) / 1000000);
        if (elapsed_ms >= timeout_ms)
            return reaped;

        usleep(20000); /* 20 ms poll interval */
    }
}

/*
 * Gracefully terminate every child:
 *   1. SIGTERM, wait up to `grace_ms` for clean exits.
 *   2. SIGKILL, wait up to SHUTDOWN_KILL_MS for stragglers.
 */
static void terminate_children(unsigned int grace_ms) {
    log_info("Sending SIGTERM to all children");
    kill(-1, SIGTERM);
    unsigned int reaped = reap_children(grace_ms);
    log_info("Reaped %u child(ren) after SIGTERM", reaped);

    log_info("Sending SIGKILL to remaining children");
    kill(-1, SIGKILL);
    reaped = reap_children(SHUTDOWN_KILL_MS);
    if (reaped > 0)
        log_info("Reaped %u child(ren) after SIGKILL", reaped);
}

/* ------------------------------------------------------------------ */
/* SysV-style service runner                                           */
/* ------------------------------------------------------------------ */

typedef struct {
    char name[64];
    int priority;
    bool is_daemon; /* filename ends in ".bg" */
} service_entry_t;

static int compare_services(const void *a, const void *b) {
    const service_entry_t *sa = a;
    const service_entry_t *sb = b;
    if (sa->priority != sb->priority)
        return sa->priority - sb->priority;
    return strcmp(sa->name, sb->name);
}

static int discover_services(service_entry_t *out, int max) {
    DIR *d = opendir(INIT_DIR);
    if (!d) {
        log_info("No %s directory, skipping services", INIT_DIR);
        return 0;
    }

    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && count < max) {
        if (ent->d_name[0] != 'S')
            continue;
        int prio;
        if (sscanf(ent->d_name, "S%2d", &prio) != 1)
            continue;

        strncpy(out[count].name, ent->d_name, sizeof(out[count].name) - 1);
        out[count].name[sizeof(out[count].name) - 1] = '\0';
        out[count].priority = prio;

        size_t len = strlen(ent->d_name);
        out[count].is_daemon =
                (len > 3 && strcmp(ent->d_name + len - 3, ".bg") == 0);
        count++;
    }
    closedir(d);
    return count;
}

typedef struct {
    const char *name;
    pid_t pid; /* 0 = free */
    time_t started;
} running_t;

static time_t now_s(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec;
}

/* Waits until at most `limit` services run. Other children, such as the menu, are left to
 * the supervisor. False when a shutdown was requested. */
static bool wait_services(running_t *running, int limit) {
    for (;;) {
        int count = 0;
        for (int i = 0; i < MAX_PARALLEL; i++) {
            running_t *r = &running[i];
            if (r->pid == 0)
                continue;
            int status = 0;
            pid_t w = waitpid(r->pid, &status, WNOHANG);
            if (w == 0 && now_s() - r->started > SERVICE_TIMEOUT_S) {
                log_warn("Service %s does not end, killing it", r->name);
                kill(r->pid, SIGKILL);
                w = waitpid(r->pid, &status, 0);
            }
            if (w == 0 || (w < 0 && errno == EINTR)) {
                count++;
                continue;
            }
            if (w > 0 && status != 0)
                log_warn("Service %s failed (%s)", r->name, status_str(status));
            r->pid = 0;
        }
        if (shutdown_requested())
            return false;
        if (count <= limit)
            return true;
        usleep(20000);
    }
}

static pid_t start_service(const service_entry_t *service) {
    char path[128];
    snprintf(path, sizeof(path), INIT_DIR "/%.63s", service->name);
    log_info("Starting %s%s", service->name, service->is_daemon ? " [bg]" : "");

    pid_t pid = fork();
    if (pid == 0) {
        if (g_local_log_fd >= 0) {
            dup2(g_local_log_fd, STDOUT_FILENO);
            dup2(g_local_log_fd, STDERR_FILENO);
        }
        execl("/bin/sh", "sh", path, "start", NULL);
        _exit(127);
    }
    if (pid < 0)
        log_error("fork() for %s failed: %s", service->name, strerror(errno));
    return pid;
}

/* Services with the same number run together, the next number waits for them. */
static void run_init_services(void) {
    service_entry_t services[MAX_SERVICES];
    int count = discover_services(services, MAX_SERVICES);
    qsort(services, (size_t) count, sizeof(service_entry_t), compare_services);

    running_t running[MAX_PARALLEL] = {0};
    for (int i = 0; i < count; i++) {
        const bool next_group = i > 0 && services[i].priority != services[i - 1].priority;
        if (!wait_services(running, next_group ? 0 : MAX_PARALLEL - 1))
            return;
        pid_t pid = start_service(&services[i]);
        if (pid < 0 || services[i].is_daemon)
            continue;
        for (int slot = 0; slot < MAX_PARALLEL; slot++)
            if (running[slot].pid == 0) {
                running[slot] = (running_t) {services[i].name, pid, now_s()};
                break;
            }
    }
    if (!wait_services(running, 0))
        return;
    log_info("All %d services started", count);
    sync_logs();
}

/* ------------------------------------------------------------------ */
/* GUI menu launcher                                                   */
/* ------------------------------------------------------------------ */

static void launch_configured_menu(void) {
    log_info("Executing MENU target: %s", g_cfg_menu);

    /* If target does not exist or is not executable, exit immediately to trigger system shutdown */
    if (access(g_cfg_menu, X_OK) != 0) {
        log_error("FATAL: Configured MENU '%s' not found or not executable: %s. Shutting down brick.",
                  g_cfg_menu, strerror(errno));
        _exit(127);
    }

    /* Execute the binary or shell script directly */
    execl(g_cfg_menu, g_cfg_menu, NULL);

    /* Fallback to /bin/sh only if direct exec failed (e.g. script without shebang) */
    execl("/bin/sh", "sh", g_cfg_menu, NULL);

    log_error("FATAL: Failed to execute MENU '%s': %s. Shutting down brick.",
              g_cfg_menu, strerror(errno));
    _exit(127);
}

/* ------------------------------------------------------------------ */
/* Splash thread                                                       */
/* ------------------------------------------------------------------ */

static void *splash_thread(void *arg) {
    (void) arg;
    /* The menu is loading at the same time and it must not wait for the pictures. */
    setpriority(PRIO_PROCESS, (id_t) syscall(SYS_gettid), 10);
    ev3_boot_anim_start(); /* LEDs */
    if (lcd_open() == 0) {
        boot_mark("display on");
        anim_power_on_sequence();
        lcd_close();
    } else {
        log_warn("Splash thread: cannot open LCD device");
    }
    ev3_boot_anim_stop(); /* from now on the LEDs and the display belong to the menu */
    unlink(BOOT_ANIM_LOCK);
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Shutdown / reboot                                                   */
/* ------------------------------------------------------------------ */

static void stop_motors(void) {
    for (int port = 4; port <= 7; port++)
        ev3_c_motor_stop(port, 0 /* Coast */);
}

static void run_shutdown_helper(const char *mode_flag) {
    pid_t pid = fork();
    if (pid == 0) {
        execl("/usr/bin/shutdown", "shutdown", mode_flag, NULL);
        _exit(127);
    }
    if (pid > 0) {
        int status;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR);
    } else {
        log_warn("fork() for shutdown helper failed: %s", strerror(errno));
    }
}

/* Only the main thread calls this. */
static void do_shutdown(bool reboot_mode) {
    log_info("=== System shutdown (%s) ===",
             reboot_mode ? "reboot" : "poweroff");

    /* The only sign for the user while the programs end. */
    ev3_led_heartbeat(reboot_mode ? LED_ORANGE : LED_RED);

    /* Give user processes a generous grace period. */
    terminate_children(SHUTDOWN_GRACE_MS);

    stop_motors();

    /* Capture the final kernel ring buffer while BOOTFS is still mounted. */
    dump_dmesg_to(LOG_DMESG_FINAL);
    sync();

    if (g_cfg_shutdownani) {
        run_shutdown_helper(reboot_mode ? "-r" : "-h");
    } else if (lcd_open() == 0) {
        lcd_flush(); /* the last picture of the menu would look like a frozen brick */
        lcd_close();
    }

    /* Close persistent logs and unmount bootfs cleanly to prevent FAT corruption */
    if (g_sd_log_fd >= 0) {
        fsync(g_sd_log_fd);
        close(g_sd_log_fd);
        g_sd_log_fd = -1;
    }
    sync();
    unmount_or_detach(BOOTFS_MNT);

    log_info("Calling reboot(%s)",
             reboot_mode ? "RB_AUTOBOOT" : "RB_POWER_OFF");
    sync_logs();

    if (reboot_mode) {
        reboot(RB_AUTOBOOT);
        log_error("reboot(RB_AUTOBOOT) failed: %s", strerror(errno));
    } else {
        reboot(RB_POWER_OFF);
        log_error("reboot(RB_POWER_OFF) failed: %s", strerror(errno));
    }

    /* reboot() should not return; if it does, park here — init must not
     * exit, or the kernel would panic. */
    for (;;)
        pause();
}

/* ------------------------------------------------------------------ */
/* Supervisor loop                                                     */
/* ------------------------------------------------------------------ */

static volatile pid_t g_menu_pid = -1;

/*
 * Restart a frozen menu (WATCHDOG=1). Armed only once the running menu has
 * written MENU_HEARTBEAT, so MENU targets without a heartbeat are left alone.
 * Content is compared rather than mtime, because the clock jumps on NTP sync.
 */
static void *menu_watchdog_thread(void *arg) {
    (void) arg;
    char last[32] = "";
    pid_t last_pid = -1;
    struct timespec changed, now;
    clock_gettime(CLOCK_MONOTONIC, &changed);

    while (!shutdown_requested()) {
        sleep(2);
        clock_gettime(CLOCK_MONOTONIC, &now);

        char cur[32] = "";
        pid_t pid = g_menu_pid;
        int fd = open(MENU_HEARTBEAT, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            ssize_t n = read(fd, cur, sizeof(cur) - 1);
            cur[n > 0 ? n : 0] = '\0';
            close(fd);
        }
        if (pid <= 0 || fd < 0 || pid != last_pid || strcmp(cur, last) != 0) {
            last_pid = pid;
            memcpy(last, cur, sizeof(last));
            changed = now;
            continue;
        }
        if (now.tv_sec - changed.tv_sec < WATCHDOG_TIMEOUT_S)
            continue;

        log_error("Menu (pid %d) frozen for %d s; stopping motors and restarting it",
                  (int) pid, WATCHDOG_TIMEOUT_S);
        stop_motors();
        unlink(MENU_HEARTBEAT);
        kill(pid, SIGKILL); /* the supervisor loop reaps and relaunches it */
        changed = now;
    }
    return NULL;
}

static pid_t start_menu(void) {
    pid_t pid = fork();
    if (pid == 0) {
        int log_fd = open("/media/bootfs/menu.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (log_fd >= 0) {
            dup2(log_fd, STDOUT_FILENO);
            dup2(log_fd, STDERR_FILENO);
            close(log_fd);
        } else if (g_local_log_fd >= 0) {
            dup2(g_local_log_fd, STDOUT_FILENO);
            dup2(g_local_log_fd, STDERR_FILENO);
        }
        launch_configured_menu(); /* never returns */
    }
    if (pid < 0)
        log_error("fork() failed: %s", strerror(errno));
    g_menu_pid = pid;
    return pid;
}

/* Keeps the menu running and reaps all other children until a shutdown. */
static void supervise_menu(pid_t menu_pid, struct timespec started) {
    int restart_count = 0;

    while (!shutdown_requested()) {
        if (menu_pid < 0) {
            sleep(2);
        } else {
            int status = 0;
            pid_t w = waitpid(-1, &status, 0);
            if (w < 0 && errno == EINTR)
                continue;
            if (w > 0 && w != menu_pid) {
                /* a daemon or an orphan */
                log_debug("Supervisor reaped child pid=%d (%s)", w, status_str(status));
                continue;
            }
            if (w < 0)
                log_error("waitpid() failed: %s", strerror(errno));

            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            long runtime = (long) (now.tv_sec - started.tv_sec);
            g_menu_pid = -1;
            log_info("Menu exited after %ld s (%s)", runtime, status_str(status));
            if (runtime < 2 && WIFEXITED(status) && WEXITSTATUS(status) == 127) {
                log_error("Menu binary failed immediately (code 127); shutting down system.");
                return;
            }
            if (access(MENU_EXIT_FLAG, F_OK) == 0) {
                log_info("Detected %s, stopping supervisor", MENU_EXIT_FLAG);
                return;
            }
            restart_count = runtime > 30 ? 0 : restart_count + 1;
            if (restart_count > 5) {
                log_warn("Menu crashed %d times in a row; cooling down for 10 s", restart_count);
                sleep(10);
                restart_count = 0;
            } else if (restart_count > 1) {
                sleep(1);
            }
            if (shutdown_requested())
                return;
        }
        log_info("Launching GUI menu again");
        clock_gettime(CLOCK_MONOTONIC, &started);
        menu_pid = start_menu();
    }
}

/* After an update the menu must work for 10 s. When it does not start at all, the brick
 * starts again, and the third time update_at_boot() takes the old version back. */
static void *confirm_update_thread(void *arg) {
    const char *flag = arg;
    int good = 0;
    for (int i = 0; i < 45 && good < 10 && !shutdown_requested(); i++) {
        good = !flag || access(flag, F_OK) == 0 ? good + 1 : 0;
        sleep(1);
    }
    if (shutdown_requested())
        return NULL;
    if (good < 10) {
        log_error("The menu of the new version does not work, restarting");
        kill(getpid(), SIGINT);
    } else if (update_confirm("")) {
        log_info("The update is finished");
        if (fork() == 0) {
            execl("/bin/sh", "sh", "-c", "nice rm -rf /.update", NULL);
            _exit(127);
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int main(int argc, char **argv) {
    /* update.sh asks whether this program can run at all */
    if (argc == 2 && strcmp(argv[1], "--check") == 0)
        return 0;

    clock_gettime(CLOCK_MONOTONIC, &g_start_time);

    if (getpid() == 1) {
        /* Standard init hygiene. */
        chdir("/");
        umask(0);

        /* Set standard system PATH and environment for all child processes */
        setenv("PATH", "/usr/local/bin:/usr/bin:/bin:/usr/local/sbin:/usr/sbin:/sbin:/home/root/bricked/bin", 1);
        setenv("HOME", "/home/root", 1);
        setenv("USER", "root", 1);
        setenv("BRICKED_HOME", "/home/root/bricked", 1);

        preload_menu();
        early_mounts();
        release_console();
        prepare_dev_nodes();
        install_update();
        open_logs();
    }

    install_signal_handlers();

    log_info("========================================");
    log_info("  BRICKED OS Supervisor (PID 1 active) ");
    log_info("========================================");

    ev3_c_led_set(LED_GREEN, LED_GREEN);
    char hw_rev[16], serial[32];
    ev3_c_board_hw_rev(hw_rev, sizeof(hw_rev));
    ev3_c_board_serial_num(serial, sizeof(serial));
    log_info("Hardware: EV3 %s, serial number %s, battery %d mV (%d mA)", hw_rev, serial,
             ev3_c_battery_get_voltage_mv(), ev3_c_battery_get_current_ma());

    unlink(BOOT_LOCK_FLAG);
    unlink(MENU_READY);
    unlink(BOOT_PROGRESS);
    unlink(MENU_HEARTBEAT);

    /* Load EV3BOOT.INI early to inspect BOOTANI, WATCHDOG and MENU */
    load_boot_ini();

    /* Only the default menu reports that it is ready. Another program may need the services. */
    const bool other_menu = strcmp(g_cfg_menu, DEFAULT_MENU_BIN) != 0 && strcmp(g_cfg_menu, START_MENU_SCRIPT) != 0;

    boot_mark("PID 1");
    bool splash_started = false;
    pthread_t splash_tid;
    if (g_cfg_bootani) {
        int lock = open(BOOT_ANIM_LOCK, O_WRONLY | O_CREAT, 0644);
        if (lock >= 0)
            close(lock);
        splash_started = pthread_create(&splash_tid, NULL, splash_thread, NULL) == 0;
        if (!splash_started) {
            log_warn("Failed to create splash thread; continuing without splash");
            unlink(BOOT_ANIM_LOCK);
        }
    }

    pid_t menu_pid = -1;
    struct timespec menu_started;
    if (other_menu) {
        run_init_services();
        anim_boot_stop = 1;
        if (splash_started)
            pthread_join(splash_tid, NULL);
    }

    /* The menu goes first and alone. It needs none of the services, and they only
     * slow it down: there is one processor and one SD card. */
    log_info("Launching GUI menu");
    clock_gettime(CLOCK_MONOTONIC, &menu_started);
    if (!shutdown_requested())
        menu_pid = start_menu();

    if (!other_menu) {
        for (int i = 0; i < 500 && access(MENU_READY, F_OK) != 0 && !shutdown_requested()
                        && menu_pid > 0 && kill(menu_pid, 0) == 0; i++)
            usleep(10000);
        anim_boot_stop = 1;
        run_init_services();
        if (splash_started)
            pthread_join(splash_tid, NULL);
    }
    boot_mark("services started");

    /* Tell user space that initialisation is complete. */
    int bfd = open(BOOT_LOCK_FLAG, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (bfd >= 0)
        close(bfd);

    /* Writing to the SD card is slow, so it is done when the menu already works. */
    /* The first heartbeat comes after the menu has written its time. */
    for (int i = 0; i < 100 && !other_menu && access(MENU_HEARTBEAT, F_OK) != 0 && !shutdown_requested(); i++)
        usleep(10000);
    log_boot_times();
    dump_dmesg_to(LOG_DMESG_BOOT);
    sync_logs();

    pthread_t klog_tid, batt_tid, wd_tid;
    if (pthread_create(&klog_tid, NULL, klog_dumper_thread, NULL) != 0
        || pthread_create(&batt_tid, NULL, battery_supervisor_thread, NULL) != 0)
        log_warn("Failed to create the threads for the log and the battery");
    if (access("/.update/state", F_OK) == 0) {
        pthread_t update_tid;
        if (pthread_create(&update_tid, NULL, confirm_update_thread, other_menu ? NULL : MENU_READY) == 0)
            pthread_detach(update_tid);
    }
    if (g_cfg_watchdog && pthread_create(&wd_tid, NULL, menu_watchdog_thread, NULL) != 0)
        log_warn("Failed to create menu watchdog thread");

    supervise_menu(menu_pid, menu_started);

    bool reboot_mode = (g_reboot_requested != 0);
    do_shutdown(reboot_mode);

    return 0; /* unreachable */
}
