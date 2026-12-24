#ifndef UPDATE_H
#define UPDATE_H

/* Installs an update that a computer has prepared in /.update, see update.c.
 * root and boot are the folders of the two partitions, "" and "/media/bootfs" on the brick. */
enum update_result {
    UPDATE_NONE,    /* nothing to do */
    UPDATE_RESTART, /* files have changed, start /sbin/init again */
    UPDATE_REBOOT,  /* the kernel has changed as well */
};

typedef void (*update_progress)(int done, int all);

enum update_result update_at_boot(const char *root, const char *boot, update_progress progress);

/* The menu works, so the new version is good. Returns 1 when there is something to delete in /.update. */
int update_confirm(const char *root);

#endif
