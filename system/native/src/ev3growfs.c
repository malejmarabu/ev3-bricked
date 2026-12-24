/*
 * ev3growfs.c - grow the mounted EXT4 root partition to the end of the SD card
 *
 * Usage: ev3growfs DISK PARTITION PARTNO MOUNTPOINT
 *        ev3growfs /dev/mmcblk0 /dev/mmcblk0p2 2 /
 *
 * The root filesystem is mounted while this runs, so BLKRRPART (fdisk,
 * partprobe) fails with EBUSY. BLKPG_RESIZE_PARTITION resizes one partition
 * in use and EXT4_IOC_RESIZE_FS grows EXT4 online, so neither sfdisk nor
 * resize2fs is needed in the image.
 *
 * Every step is idempotent: an interrupted run is completed by the next one.
 * Exit status: 0 = filesystem fills the card, 1 = failure (safe to retry).
 */
#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <linux/blkpg.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/vfs.h>
#include <unistd.h>

#ifndef EXT4_IOC_RESIZE_FS
#define EXT4_IOC_RESIZE_FS _IOW('f', 16, uint64_t)
#endif

#define SECTOR     512u
#define ALIGN_SECT 2048u /* keep the end on a 1 MiB boundary */
#define MBR_TABLE  446
#define MBR_ENTRY  16
#define TYPE_LINUX 0x83

static int fail(const char *what) {
    fprintf(stderr, "ev3growfs: %s: %s\n", what, strerror(errno));
    return 1;
}

static int refuse(const char *why) {
    fprintf(stderr, "ev3growfs: %s, nothing changed\n", why);
    return 1;
}

static uint32_t get_le32(const unsigned char *p) {
    return (uint32_t) p[0] | (uint32_t) p[1] << 8 |
           (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
}

static void put_le32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char) v;
    p[1] = (unsigned char) (v >> 8);
    p[2] = (unsigned char) (v >> 16);
    p[3] = (unsigned char) (v >> 24);
}

int main(int argc, char **argv) {
    if (argc != 5) {
        fprintf(stderr, "usage: %s DISK PARTITION PARTNO MOUNTPOINT\n", argv[0]);
        return 1;
    }
    int partno = atoi(argv[3]);
    if (partno < 1 || partno > 4)
        return refuse("partition number must be 1-4");

    int disk = open(argv[1], O_RDWR | O_CLOEXEC);
    if (disk < 0)
        return fail(argv[1]);

    uint64_t disk_bytes = 0;
    if (ioctl(disk, BLKGETSIZE64, &disk_bytes) < 0)
        return fail("BLKGETSIZE64 (disk)");

    unsigned char mbr[SECTOR];
    if (pread(disk, mbr, sizeof(mbr), 0) != (ssize_t) sizeof(mbr))
        return fail("read MBR");
    if (mbr[510] != 0x55 || mbr[511] != 0xAA)
        return refuse("no MBR signature");

    unsigned char *entry = mbr + MBR_TABLE + (partno - 1) * MBR_ENTRY;
    uint32_t start = get_le32(entry + 8);
    uint32_t old_len = get_le32(entry + 12);
    if (entry[4] != TYPE_LINUX || start == 0 || old_len == 0)
        return refuse("not a Linux partition");

    /* Growing is safe only if no other partition lies behind this one. */
    for (int i = 0; i < 4; i++) {
        const unsigned char *e = mbr + MBR_TABLE + i * MBR_ENTRY;
        if (i != partno - 1 && get_le32(e + 12) != 0 && get_le32(e + 8) > start)
            return refuse("another partition follows");
    }

    uint64_t end = disk_bytes / SECTOR;
    if (end > UINT32_MAX)
        end = UINT32_MAX; /* MBR limit */
    end -= end % ALIGN_SECT;

    if (end > (uint64_t) start + old_len) {
        put_le32(entry + 12, (uint32_t) (end - start));
        if (pwrite(disk, mbr, sizeof(mbr), 0) != (ssize_t) sizeof(mbr))
            return fail("write MBR");
        if (fsync(disk) < 0)
            return fail("sync MBR");
    }
    uint64_t part_bytes = (uint64_t) get_le32(entry + 12) * SECTOR;

    int part = open(argv[2], O_RDONLY | O_CLOEXEC);
    if (part < 0)
        return fail(argv[2]);
    uint64_t live_bytes = 0;
    if (ioctl(part, BLKGETSIZE64, &live_bytes) < 0)
        return fail("BLKGETSIZE64 (partition)");

    if (live_bytes < part_bytes) {
        struct blkpg_partition bp;
        memset(&bp, 0, sizeof(bp));
        bp.start = (long long) start * SECTOR;
        bp.length = (long long) part_bytes;
        bp.pno = partno;
        struct blkpg_ioctl_arg arg;
        memset(&arg, 0, sizeof(arg));
        arg.op = BLKPG_RESIZE_PARTITION;
        arg.datalen = sizeof(bp);
        arg.data = &bp;
        if (ioctl(disk, BLKPG, &arg) < 0)
            return fail("BLKPG_RESIZE_PARTITION");
    }

    int root = open(argv[4], O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (root < 0)
        return fail(argv[4]);
    struct statfs fs;
    if (fstatfs(root, &fs) < 0)
        return fail("statfs");
    uint64_t blocks = part_bytes / (uint64_t) fs.f_bsize;
    if (ioctl(root, EXT4_IOC_RESIZE_FS, &blocks) < 0)
        return fail("EXT4_IOC_RESIZE_FS");

    sync();
    printf("ev3growfs: %s now spans %llu MiB\n", argv[2],
           (unsigned long long) (part_bytes >> 20));
    return 0;
}
