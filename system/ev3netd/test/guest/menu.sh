. /nettest/lib.sh
ap_start
[ -e /dev/fb0 ] || dd if=/dev/zero of=/dev/fb0 bs=91136 count=1 2>/dev/null
mkdir -p /etc /home/root/bricked/programs /home/root/bricked/samples/inner /tmp/d/e
printf 'import time\nfor i in range(3): print("hello", i); time.sleep(.2)\n' > /home/root/bricked/programs/hello.py
printf '#!/bin/sh\ntrap "" INT TERM\nwhile :; do sleep 1; done\n' > /home/root/bricked/programs/stubborn.sh
cp /home/root/bricked/programs/hello.py /home/root/bricked/samples/
touch /tmp/d/e/file
boot
wait_for 10 "the adapter is ready" is wifi.state idle
python3 /nettest/menu.py; fails=$((fails + $?))
finish
