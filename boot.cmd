setenv verify n
fatload mmc 0 0xc0007fc0 uImage
setenv bootargs "console=tty0 root=/dev/mmcblk0p2 rootfstype=ext4 rw rootwait panic=10 lpj=749568 printk.time=1 driver_async_probe=ohci-da8xx"
bootm 0xc0007fc0
