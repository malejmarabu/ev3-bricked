# Common part of the tests that run inside QEMU.
export PATH=/usr/local/bin:/usr/bin:/bin:/usr/local/sbin:/usr/sbin:/sbin HOME=/home/root
fails=0

result() { # result <exit code> <text> [detail]
	if [ "$1" = 0 ]; then echo "ok    $2 ($(cut -d' ' -f1 /proc/uptime) s)"
	else echo "FAIL  $2: $3"; fails=$((fails + 1)); fi
}
field() { ev3net status | sed -n "s/^$1	//p"; }

wait_for() { # wait_for <seconds> <text> <command...>
	n=$(($1 * 4)) text=$2; shift 2
	while [ $n -gt 0 ]; do
		if "$@" >/dev/null 2>&1; then result 0 "$text"; return 0; fi
		usleep 250000; n=$((n - 1))
	done
	result 1 "$text" "timeout"; return 1
}
is() { [ "$(field "$1")" = "$2" ]; }

# The tool of a computer. ev3 <transport=address> <arguments>
ev3() { to=$1; shift; EV3_ADDRESS="$to" EV3_HOME="${pc_home:-/tmp/ev3home}" PYTHONPATH=/nettest python3 -m ev3tool "$@"; }
link_start() {
	mkdir -p /home/root/bricked/programs
	ev3link 2>/run/ev3/link.log &
	printf 'import sys\nprint("ahoj", sys.argv[1:], input())\nsys.exit(3)\n' > /tmp/prog.py
}
check_link() { # check_link <text> <transport=address>, runs a program
	EV3_HOME="${pc_home:-/tmp/ev3home}" PYTHONPATH=/nettest $in_pc python3 -m ev3tool quit
	out=$(echo vstup | EV3_ADDRESS="$2" EV3_HOME="${pc_home:-/tmp/ev3home}" PYTHONPATH=/nettest $in_pc python3 -m ev3tool run --wait 60 /tmp/prog.py x 2>/tmp/err); code=$?
	[ $code = 3 ] && [ "$out" = "ahoj ['x'] vstup" ]; result $? "$1" "$code $out $(cat /tmp/err /run/ev3/link.log)"
}

# The "computer" has its own network stack.
pc_start() { unshare -n sleep 100000 & pc_pid=$!; usleep 300000; pc ifconfig lo up; }
pc() { [ "$in_own_stack" = no ] && { "$@"; return; }; nsenter -t "$pc_pid" -n "$@"; }

# wlan1 is the access point, wlan0 the adapter of the brick
ap() { # ap <ssid> <password>
	[ -z "$ap_pid" ] || { kill $ap_pid; sleep 1; }
	printf 'interface=wlan1\nssid=%s\nchannel=1\nhw_mode=g\nwpa=2\nwpa_key_mgmt=WPA-PSK\nrsn_pairwise=CCMP\nwpa_passphrase=%s\n' "$1" "$2" > /tmp/ap.conf
	[ -n "$2" ] || sed -i '/wpa/d;/rsn/d' /tmp/ap.conf
	hostapd /tmp/ap.conf > /tmp/ap.log 2>&1 & ap_pid=$!
	sleep 2; ifconfig wlan1 192.168.7.1 netmask 255.255.255.0
}
ap_start() {
	ap "Doma 5%" tajneheslo
	printf 'interface wlan1\nstart 192.168.7.20\nend 192.168.7.30\nopt router 192.168.7.254\nopt dns 192.168.7.1\nopt subnet 255.255.255.0\nlease_file /tmp/l\npidfile /tmp/p\n' > /tmp/d.conf
	: > /tmp/l; udhcpd -f /tmp/d.conf >/dev/null 2>&1 &
}

boot() {
	mkdir -p /run/ev3 /run/dbus /dev/pts /sys/kernel/config
	mount -t devpts devpts /dev/pts 2>/dev/null
	rm -rf /var/run; ln -s /run /var/run
	ln -sf ev3netd /usr/bin/ev3net
	ev3netd 2>/run/ev3/netd.log &
	netd=$!
	wait_for 10 "the service answers" ev3net status
}

finish() {
	kill -0 "$netd" 2>/dev/null; result $? "the service still runs" "it has crashed"
	[ "$fails" = 0 ] || { echo "--- ev3netd log"; cat /run/ev3/netd.log; ev3net status; ifconfig -a; }
	dmesg | grep -E 'WARNING:|BUG:|Oops|inconsistent lock' | grep -v "${known_warning:-nothing}" && fails=$((fails + 1))
	grep -E 'Vm(RSS|HWM)' /proc/$netd/status
	link=$(pidof ev3link) && echo "      ev3link: $(grep VmRSS /proc/$link/status)"
	echo "RESULT $fails failures"
}
