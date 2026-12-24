. /nettest/lib.sh
pc_start
in_own_stack=yes
mkdir -p /tmp/pc; echo 'echo "$1 $ip" >> /tmp/pc/lease; [ "$1" = bound ] && ifconfig $interface $ip netmask $subnet; exit 0' > /tmp/pc/script
sed -i '1i#!/bin/sh' /tmp/pc/script; chmod 755 /tmp/pc/script

host_interface() { # the host side of the cable
	for d in /sys/class/net/*; do
		case "$(readlink "$d/device/driver")" in */cdc_ncm|*/rndis_host|*/cdc_ether) echo "${d##*/}"; return 0;; esac
	done; return 1
}
take_cable() { # gives the cable to the computer
	wait_for 10 "$1: the computer sees the network" host_interface || return
	cable=$(host_interface); driver=$(readlink /sys/class/net/$cable/device/driver)
	mac=$(cat /sys/class/net/$cable/address); echo "      $cable ${driver##*/} $mac"
	# not in the moment when its driver is still registering it
	sleep 1
	[ "$in_own_stack" = yes ] || { ifconfig "$cable" up; return; }
	ip link set "$cable" netns "$pc_pid"; pc ifconfig "$cable" up
}
check_server() {
	rm -f /tmp/pc/lease
	pc udhcpc -i "$cable" -n -q -t 8 -T 1 -s /tmp/pc/script >/dev/null 2>&1
	grep -q 'bound 10.0.1' /tmp/pc/lease 2>/dev/null; result $? "$1: the computer got an address" "$(cat /tmp/pc/lease 2>&1) $(pc cat /sys/class/net/$cable/carrier /proc/net/dev ) $(cat /sys/class/net/usb0/carrier; grep -E "usb|br0" /proc/net/dev; ls /sys/class/net/br0/brif; cat /sys/class/net/br0/brif/*/state) $(tail -n 5 /run/ev3/netd.log)"
	[ "$1" = rndis ] || { pc ping -c 2 -W 2 10.0.1.1 >/dev/null 2>&1; result $? "$1: ping" "no answer"; }
	is lan.role server; result $? "$1: the brick is the server" "$(field lan.role)"
}

boot
take_cable auto
check_server auto
[ "${driver##*/}" = cdc_ncm ]; result $? "auto: NCM is the first choice" "$driver"
first_mac=$mac
link_start
sleep 1
in_pc="nsenter -t $pc_pid -n"
check_link "a program over the cable" usb=10.0.1.1
check_link "the cable gave the computer a key" wifi=10.0.1.1
pc_home=/tmp/stranger
EV3_ADDRESS=wifi=10.0.1.1 EV3_HOME=/tmp/stranger PYTHONPATH=/nettest $in_pc python3 -m ev3tool ls --wait 90 2>&1 | grep -q 'does not know'; result $? "no key, no access" "$(cat /run/ev3/link.log)"
EV3_HOME=/tmp/stranger PYTHONPATH=/nettest $in_pc python3 -m ev3tool quit
pc_home=
pc python3 /nettest/names.py EV3.local ev3; result $? "ev3.local and discovery" "no answer"

ev3net ssh password ab 2>/dev/null; [ $? = 1 ]; result $? "a short password is refused" "accepted"
[ "$(field ssh.running)" = 0 ]; result $? "no SSH without a password" "runs"
ev3net ssh password robot5; result $? "password" "refused"
wait_for 20 "SSH banner" sh -c "pc() { nsenter -t $pc_pid -n \"\$@\"; }; (sleep 2) | pc nc 10.0.1.1 22 | grep -q SSH-2.0"
pc python3 -c 'from ev3core import Network; c = Network.connect("ev3.local", 22); print(c.address, c.receive(5000))' > /tmp/pc/api 2>&1
grep -q '^10.0.1.1 SSH-2.0' /tmp/pc/api; result $? "Network.connect finds ev3.local" "$(cat /tmp/pc/api)"
/usr/lib/sftp-server -h 2>&1 | grep -qi usage; result $? "SFTP server starts" "missing library"

ev3net usb mode rndis; result $? "mode rndis" failed
# The ECM driver of Linux loses its carrier when the interface changes the network
# stack, so here the computer and the brick share one.
in_own_stack=no
take_cable rndis
check_server rndis
ifconfig "$cable" 0.0.0.0
in_own_stack=yes
ev3net usb mode ncm; result $? "mode ncm" failed
take_cable ncm
[ "$mac" = "$first_mac" ]; result $? "the same address every time" "$mac $first_mac"

# the computer shares its Internet
pc ifconfig "$cable" 192.168.137.1 netmask 255.255.255.0
printf 'interface %s\nstart 192.168.137.20\nend 192.168.137.30\nopt router 192.168.137.1\nopt dns 192.168.137.1\nopt subnet 255.255.255.0\nlease_file /tmp/pc/l\npidfile /tmp/pc/p\n' "$cable" > /tmp/pc/dhcpd.conf
: > /tmp/pc/l; pc udhcpd -f /tmp/pc/dhcpd.conf >/dev/null 2>&1 &
wait_for 45 "the brick is a client of a sharing computer" is lan.role client
field lan.ip | grep -q '^192.168.137'; result $? "address from the computer" "$(field lan.ip)"
is net.gateway 192.168.137.1; result $? "route to the Internet" "$(field net.gateway)"
grep -q 192.168.137.1 /etc/resolv.conf; result $? "name server" "$(cat /etc/resolv.conf)"

ev3net usb mode serial; result $? "mode serial" failed
wait_for 10 "the computer sees a serial port" test -e /dev/ttyACM0
stty -F /dev/ttyACM0 raw -echo 2>/dev/null
(for i in 1 2 3; do sleep 2; printf '\necho sum-$((20+3))\n'; done) > /dev/ttyACM0 &
timeout 9 cat /dev/ttyACM0 > /tmp/pc/serial 2>/dev/null
grep -q sum-23 /tmp/pc/serial; result $? "console on the serial port" "$(cat /tmp/pc/serial)"

# a computer without drivers
echo 0 > /sys/bus/usb/drivers_autoprobe
ev3net usb mode auto; result $? "mode auto" failed
wait_for 30 "auto: another profile after no driver" is usb.profile rndis
wait_for 55 "the menu knows that the computer is silent" is usb.state silent
# The controller of the brick says "suspended" when the cable is disconnected. The one
# of the test cannot, so it gets another file.
state=/sys/class/udc/$(ls /sys/class/udc)/state
cable() { echo "$1" > /tmp/state; ifconfig lo down; ifconfig lo up; sleep 1; }
echo configured > /tmp/state; mount --bind /tmp/state "$state"
cable suspended; sleep 3
cable configured
is usb.state connecting; result $? "the cable is connected again: a new attempt" "$(field usb.state)"
wait_for 30 "and another profile is tried again" is usb.profile rndis
umount "$state"
echo 1 > /sys/bus/usb/drivers_autoprobe
ev3net usb mode auto; take_cable again
echo configured > /tmp/state; mount --bind /tmp/state "$state"; cable configured
is usb.state connected; result $? "connected" "$(field usb.state)"
cable suspended
wait_for 15 "no cable after a connection" is usb.state unplugged
umount "$state"; cable x
ev3net usb mode off; result $? "mode off" failed
is usb.state off; result $? "USB is off" "$(field usb.state)"
mkdir -p /media/bootfs; ev3net report; result $? "report" failed
grep -q 'usb.mode	off' /media/bootfs/EV3REPORT.TXT && grep -q '^===== dmesg' /media/bootfs/EV3REPORT.TXT; result $? "the report has everything" "$(head -c 600 /media/bootfs/EV3REPORT.TXT)"
finish
