/* update.c - the second half of an update of the system
 *
 * A computer (tools/ev3) writes into /.update:
 *   files/<sha256>  new files, checked by /usr/lib/ev3/update.sh
 *   plan            what to do with them, one step on a line:
 *       F <mode> <sha256> <time> <path>   move the file to its place
 *       C <mode> <sha256> <time> <path>   the same, but it is needed once more
 *       L <target><tab><path>             symbolic link
 *       D <mode> <path>                   folder
 *       X <path>                          delete
 *       B <sha256> <name>                 file of the boot partition
 *   state           "ready", then "applying", then "trial <number of starts>"
 *
 * PID 1 does the steps before it starts anything else. Every step can be done again, so
 * when the power goes away in the middle, the next start goes on. The old files stay in
 * /.update/old until the menu works. When it does not work after TRIALS starts, they
 * come back.
 */
#define _GNU_SOURCE

#include "update.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TRIALS 3
#define PATH_SIZE 1024

static const char *g_root, *g_boot;

static void where(char *out, const char *format, const char *name) {
    int n = snprintf(out, PATH_SIZE, "%s", g_root);
    snprintf(out + n, (size_t) (PATH_SIZE - n), format, name);
}

static int exists(const char *path) {
    struct stat s;
    return lstat(path, &s) == 0;
}

static void sync_folder(const char *path) {
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return;
    fsync(fd);
    close(fd);
}

static int read_state(char *out, size_t size) {
    char path[PATH_SIZE];
    where(path, "/.update/%s", "state");
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, out, size - 1);
    close(fd);
    out[n > 0 ? n : 0] = '\0';
    out[strcspn(out, "\n")] = '\0';
    return 1;
}

static int write_file(const char *path, const char *text) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    size_t n = strlen(text);
    int ok = write(fd, text, n) == (ssize_t) n && fsync(fd) == 0;
    close(fd);
    return ok ? 0 : -1;
}

static void write_state(const char *text) {
    char part[PATH_SIZE], path[PATH_SIZE], folder[PATH_SIZE];
    where(part, "/.update/%s", "state.new");
    where(path, "/.update/%s", "state");
    where(folder, "/.update%s", "");
    if (write_file(part, text) == 0) rename(part, path);
    sync_folder(folder);
}

static int copy_file(const char *from, const char *to) {
    int in = open(from, O_RDONLY | O_CLOEXEC);
    if (in < 0) return -1;
    int out = open(to, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out < 0) {
        close(in);
        return -1;
    }
    static char buffer[65536];
    ssize_t n;
    int ok = 1;
    while (ok && (n = read(in, buffer, sizeof buffer)) != 0)
        ok = n > 0 && write(out, buffer, (size_t) n) == n;
    ok = ok && fsync(out) == 0;
    close(in);
    if (close(out) != 0) ok = 0;
    if (!ok) unlink(to);
    return ok ? 0 : -1;
}

static void make_parents(const char *path) {
    char p[PATH_SIZE];
    snprintf(p, sizeof p, "%s", path);
    for (char *slash = strchr(p + strlen(g_root) + 1, '/'); slash; slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        mkdir(p, 0755);
        *slash = '/';
    }
}

/* Keeps the old file, or a note that there was none. Only the first time. */
static int keep(int step, const char *path) {
    char old[PATH_SIZE], none[PATH_SIZE], name[32];
    snprintf(name, sizeof name, "%d", step);
    where(old, "/.update/old/%s", name);
    where(none, "/.update/old/%s.none", name);
    if (exists(old) || exists(none)) return 0;
    if (!exists(path)) return write_file(none, "");
    return linkat(AT_FDCWD, path, AT_FDCWD, old, 0);
}

struct step {
    char kind;
    unsigned mode;
    long time;
    char *data;   /* SHA-256 or the target of a link */
    char *path;
};

static char *word(char **rest) {
    char *start = *rest, *space = start ? strchr(start, ' ') : NULL;
    if (space) *space = '\0';
    *rest = space ? space + 1 : NULL;
    return start;
}

static int parse(char *line, struct step *s) {
    line[strcspn(line, "\n")] = '\0';
    char *rest = line;
    char *kind = word(&rest);
    memset(s, 0, sizeof *s);
    if (!kind || strlen(kind) != 1 || !rest) return -1;
    s->kind = *kind;
    switch (s->kind) {
        case 'F':
        case 'C': {
            char *mode = word(&rest);
            s->data = word(&rest);
            char *time = word(&rest);
            if (!time) return -1;
            s->mode = (unsigned) strtoul(mode, NULL, 8);
            s->time = atol(time);
            break;
        }
        case 'D':
            s->mode = (unsigned) strtoul(word(&rest), NULL, 8);
            break;
        case 'L': {
            char *tab = strchr(rest, '\t');
            if (!tab) return -1;
            *tab = '\0';
            s->data = rest;
            rest = tab + 1;
            break;
        }
        case 'B':
            s->data = word(&rest);
            break;
        case 'X':
            break;
        default:
            return -1;
    }
    s->path = rest;
    /* only files below the root, whatever the plan says */
    return !rest || !*rest || *rest == '/' || strstr(rest, "..") || (s->data && strlen(s->data) > PATH_MAX / 8) ? -1 : 0;
}

static int install_file(const struct step *s, const char *path) {
    char source[PATH_SIZE], part[PATH_SIZE];
    where(source, "/.update/files/%s", s->data);
    where(part, "/.update/%s", "part");
    if (s->kind == 'C') {
        if (!exists(source)) return exists(path) ? 0 : -1;
        if (copy_file(source, part) != 0) return -1;
        snprintf(source, sizeof source, "%s", part);
    } else if (!exists(source)) {
        return exists(path) ? 0 : -1; /* it was done before the power went away */
    }
    const struct timespec times[2] = {{s->time, 0}, {s->time, 0}};
    chmod(source, (mode_t) s->mode);
    utimensat(AT_FDCWD, source, times, 0);
    return rename(source, path);
}

/* The old file stays as <name>.old, there it can also be found with a computer. */
static int install_boot(const struct step *s) {
    char source[PATH_SIZE], part[PATH_SIZE], path[PATH_SIZE], old[PATH_SIZE], kept[PATH_SIZE];
    where(source, "/.update/files/%s", s->data);
    where(kept, "/.update/old/boot-%s", s->path);
    snprintf(path, sizeof path, "%s/%s", g_boot, s->path);
    snprintf(part, sizeof part, "%s/%s.new", g_boot, s->path);
    snprintf(old, sizeof old, "%s/%s.old", g_boot, s->path);
    if (!exists(kept)) {
        if (exists(path) && copy_file(path, old) != 0) return -1;
        sync_folder(g_boot);
        if (write_file(kept, "") != 0) return -1;
    }
    if (copy_file(source, part) != 0) return -1;
    int result = rename(part, path);
    sync_folder(g_boot);
    return result;
}

static FILE *open_plan(int *steps) {
    char path[PATH_SIZE], line[PATH_SIZE * 2];
    where(path, "/.update/%s", "plan");
    FILE *f = fopen(path, "re");
    *steps = 0;
    while (f && fgets(line, sizeof line, f)) ++*steps;
    if (f) rewind(f);
    return f;
}

static int roll_back(void) {
    char line[PATH_SIZE * 2], path[PATH_SIZE], old[PATH_SIZE], none[PATH_SIZE], name[32];
    int steps, boot = 0;
    FILE *plan = open_plan(&steps);
    for (int i = 0; plan && fgets(line, sizeof line, plan); i++) {
        struct step s;
        if (parse(line, &s) != 0) continue;
        if (s.kind == 'B') {
            char kept[PATH_SIZE];
            where(kept, "/.update/old/boot-%s", s.path);
            snprintf(path, sizeof path, "%s/%s", g_boot, s.path);
            snprintf(old, sizeof old, "%s/%s.old", g_boot, s.path);
            if (exists(kept) && exists(old)) rename(old, path);
            boot = 1;
            continue;
        }
        snprintf(name, sizeof name, "%d", i);
        where(path, "/%s", s.path);
        where(old, "/.update/old/%s", name);
        where(none, "/.update/old/%s.none", name);
        if (exists(old)) rename(old, path);
        else if (exists(none)) unlink(path);
    }
    if (plan) fclose(plan);
    return boot;
}

static void finish(const char *failed) {
    char path[PATH_SIZE], folder[PATH_SIZE];
    if (failed) { /* the computer asks for it */
        where(path, "/.update/%s", "failed");
        write_file(path, failed);
    }
    sync();
    where(path, "/.update/%s", "state");
    where(folder, "/.update%s", "");
    unlink(path);
    sync_folder(folder);
}

enum update_result update_at_boot(const char *root, const char *boot, update_progress progress) {
    char state[64], path[PATH_SIZE], line[PATH_SIZE * 2];
    g_root = root;
    g_boot = boot;
    if (!read_state(state, sizeof state)) return UPDATE_NONE;

    if (strncmp(state, "trial ", 6) == 0) {
        int starts = atoi(state + 6) + 1;
        if (starts <= TRIALS) {
            snprintf(state, sizeof state, "trial %d", starts);
            write_state(state);
            return UPDATE_NONE;
        }
        int with_boot = roll_back();
        finish("the new version did not start, the old one is back\n");
        return with_boot ? UPDATE_REBOOT : UPDATE_RESTART;
    }
    if (strcmp(state, "ready") != 0 && strcmp(state, "applying") != 0) return UPDATE_NONE;

    int steps, with_boot = 0, broken = 0;
    FILE *plan = open_plan(&steps);
    if (!plan) return UPDATE_NONE;
    write_state("applying");
    where(path, "/.update/%s", "old");
    mkdir(path, 0700);
    for (int i = 0; !broken && fgets(line, sizeof line, plan); i++) {
        struct step s;
        if (progress && i % 16 == 0) progress(i, steps);
        if (parse(line, &s) != 0) {
            broken = 1;
            break;
        }
        if (s.kind == 'B') {
            broken = install_boot(&s) != 0;
            with_boot = 1;
            continue;
        }
        where(path, "/%s", s.path);
        make_parents(path);
        if (s.kind == 'D') {
            if (mkdir(path, 0755) != 0 && errno != EEXIST) broken = 1;
            chmod(path, (mode_t) s.mode);
            continue;
        }
        if (keep(i, path) != 0) {
            broken = 1;
        } else if (s.kind == 'X') {
            unlink(path);
        } else if (s.kind == 'L') {
            char part[PATH_SIZE];
            where(part, "/.update/%s", "part");
            unlink(part);
            broken = symlink(s.data, part) != 0 || rename(part, path) != 0;
        } else {
            broken = install_file(&s, path) != 0;
        }
        if (broken) fprintf(stderr, "update: %s: %s\n", s.path, strerror(errno));
    }
    fclose(plan);
    if (broken) {
        with_boot |= roll_back();
        finish("the files could not be installed, the old version is back\n");
        return with_boot ? UPDATE_REBOOT : UPDATE_RESTART;
    }
    if (progress) progress(steps, steps);
    sync();
    write_state("trial 0");
    return with_boot ? UPDATE_REBOOT : UPDATE_RESTART;
}

int update_confirm(const char *root) {
    char state[64];
    g_root = root;
    if (!read_state(state, sizeof state) || strncmp(state, "trial ", 6) != 0) return 0;
    finish(NULL);
    return 1;
}
