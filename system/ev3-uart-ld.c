#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <dirent.h>
#include <errno.h>

#ifndef N_LEGOEV3
#define N_LEGOEV3 29
#endif

#define MAX_PORTS 4

struct port_info {
    const char *name;     /* "in1", "in2", ... */
    const char *tty;      /* "/dev/ttyS1", ... */
    int fd;
    int is_uart;
    int driver_fd;        /* sysfs files of the port */
    int status_fd;
};

static struct port_info ports[MAX_PORTS] = {
    { "in1", "/dev/ttyS1",  -1, 0, -1, -1 },
    { "in2", "/dev/ttyS0",  -1, 0, -1, -1 },
    { "in3", "/dev/ttySU1", -1, 0, -1, -1 },
    { "in4", "/dev/ttySU0", -1, 0, -1, -1 },
};

static FILE *g_log = NULL;

static void log_msg(const char *msg) {
    if (!g_log) {
        g_log = fopen("/media/bootfs/uart_ld.log", "a");
    }
    if (g_log) {
        fprintf(g_log, "%s\n", msg);
        fflush(g_log);
    }
    printf("%s\n", msg);
}

/* Reads a sysfs file and looks for a word in it. */
static int contains(int fd, const char *word, char *text, size_t size) {
    ssize_t n = fd < 0 ? -1 : pread(fd, text, size - 1, 0);
    if (n <= 0) return 0;
    text[n] = 0;
    return strstr(text, word) != NULL;
}

/* Finds the port once, its files then stay open. */
static int open_port(struct port_info *p) {
    if (p->driver_fd >= 0 && p->status_fd >= 0) return 1;
    DIR *d = opendir("/sys/class/lego-port");
    if (!d) return 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        char path[300], address[64];
        if (ent->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "/sys/class/lego-port/%s/address", ent->d_name);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        int found = contains(fd, p->name, address, sizeof(address)); /* "ev3-ports:in1" or "in1" */
        if (fd >= 0) close(fd);
        if (!found) continue;
        if (p->driver_fd < 0) {
            snprintf(path, sizeof(path), "/sys/class/lego-port/%s/driver_name", ent->d_name);
            p->driver_fd = open(path, O_RDONLY | O_CLOEXEC);
        }
        if (p->status_fd < 0) {
            snprintf(path, sizeof(path), "/sys/class/lego-port/%s/status", ent->d_name);
            p->status_fd = open(path, O_RDONLY | O_CLOEXEC);
        }
        break;
    }
    closedir(d);
    return p->driver_fd >= 0 || p->status_fd >= 0;
}

static void check_port(struct port_info *p) {
    char text[64];
    if (!open_port(p)) return;
    const int detected_uart = contains(p->driver_fd, "ev3-uart-host", text, sizeof(text)) ||
                              contains(p->status_fd, "ev3-uart", text, sizeof(text));

    if (detected_uart && p->fd < 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "[ev3-uart-ld] %s: detected UART sensor, opening %s", p->name, p->tty);
        log_msg(msg);
        int fd = open(p->tty, O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (fd < 0) {
            snprintf(msg, sizeof(msg), "[ev3-uart-ld] open %s failed: %s", p->tty, strerror(errno));
            log_msg(msg);
            return;
        }

        int ldisc = N_LEGOEV3;
        if (ioctl(fd, TIOCSETD, &ldisc) < 0) {
            snprintf(msg, sizeof(msg), "[ev3-uart-ld] ioctl TIOCSETD %d on %s failed: %s", ldisc, p->tty, strerror(errno));
            log_msg(msg);
            close(fd);
            return;
        }
        snprintf(msg, sizeof(msg), "[ev3-uart-ld] %s: successfully attached ldisc %d on %s", p->name, ldisc, p->tty);
        log_msg(msg);
        p->fd = fd;
        p->is_uart = 1;
    } else if (!detected_uart && p->fd >= 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "[ev3-uart-ld] %s: UART sensor removed, releasing %s", p->name, p->tty);
        log_msg(msg);
        int ldisc = N_TTY;
        ioctl(p->fd, TIOCSETD, &ldisc);
        close(p->fd);
        p->fd = -1;
        p->is_uart = 0;
    }
}

int main(int argc, char **argv) {
    log_msg("[ev3-uart-ld] EV3 UART Line Discipline Daemon started");
    while (1) {
        for (int i = 0; i < MAX_PORTS; i++) {
            check_port(&ports[i]);
        }
        usleep(300000);
    }
    return 0;
}
