/* SPDX-License-Identifier: GPL-2.0-only */
/* Helpers for sysfs attributes that hold a space separated list of names. */

#ifndef _LEGO_SYSFS_H_
#define _LEGO_SYSFS_H_

#include <linux/sysfs.h>

/* Append @name to the list, returns the new length of the list. */
static inline int lego_sysfs_emit_name(char *buf, int len, const char *name)
{
	return len + sysfs_emit_at(buf, len, "%s ", name);
}

/* Terminate the list: the last space becomes a newline. */
static inline ssize_t lego_sysfs_emit_end(char *buf, int len)
{
	if (!len)
		return sysfs_emit(buf, "\n");
	buf[len - 1] = '\n';

	return len;
}

#endif /* _LEGO_SYSFS_H_ */
