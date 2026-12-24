. /nettest/lib.sh
# The "brick" that others connect to.
hciattach /dev/ttyAMA2 &
sed -i 's/.*/kostka/' /etc/hostname
echo bluetooth_name=Kost > /etc/ev3net.conf
boot
wait_for 30 "Bluetooth is on" is bt.state on
link_start
half=$(printf 'A\302')
! ev3net bt name "$half" 2>/dev/null && ! ev3net bt name "$(printf 'A\nssh=1')" 2>/dev/null && is bt.name Kost; result $? "a wrong name is refused" "$(field bt.name)"
echo "      $(field bt.address) $(btmgmt --index 0 info 2>/dev/null | grep 'current settings')"
# A person at the brick refuses the first request and accepts all others.
[ -e /dev/fb0 ] || dd if=/dev/zero of=/dev/fb0 bs=91136 count=1 2>/dev/null
python3 /nettest/popup.py &
wait_for 40 "the menu changes the Bluetooth name" is bt.name Kostka
t=0
while [ $t -lt 300 ]; do
	if [ -e /run/ev3/serial ] && [ -z "$echo_pid" ]; then
		result 0 "serial port opened"
		(read -r line < /run/ev3/serial; echo "odpoved $line" > /run/ev3/serial) & echo_pid=$!
	fi
	# the other side is away for a while
	if [ -n "$echo_pid" ] && [ "$(field bt.state)" = on ]; then idle=$((idle + 1)); else idle=0; fi
	[ $idle -gt 25 ] && break
	usleep 300000; t=$((t + 1))
done
[ -n "$echo_pid" ]; result $? "the other side was here" "nobody came"
grep -q 'pairing: ' /run/ev3/netd.log; result $? "the log says how the pairing ended" "$(tail -n 20 /run/ev3/netd.log)"
ev3net bt trace > /tmp/trace; grep -E 'IO capability|code confirmed|pairing ended|new link key|link key:' /tmp/trace | tail -n 8
grep -q 'pairing ended' /tmp/trace; result $? "the trace shows the pairing" "$(wc -l < /tmp/trace) lines"
! grep 'new link key' /tmp/trace | grep -vqE ': ([0-9a-f]{2} ){5}[0-9a-f]{2} \.\.\.$'; result $? "the trace has no keys" "$(grep 'link key' /tmp/trace)"
# btvirt leaves out the IO capability request of a second pairing, so the kernel counts one
# user of the connection less. A real chip always sends it.
[ "$(grep -c '> 0031' /tmp/trace)" -lt "$(grep -c '> 0036' /tmp/trace)" ] && known_warning=hci_conn.c
mkdir -p /media/bootfs; s=$(cut -d. -f1 /proc/uptime); ev3net report; result $? "report" failed
echo "      it took $(($(cut -d. -f1 /proc/uptime) - s)) s"; grep -A1 '"Pairable"' /media/bootfs/EV3REPORT.TXT
! grep -q 'it took too long' /media/bootfs/EV3REPORT.TXT; result $? "no command of the report hangs" "$(grep -B3 'too long' /media/bootfs/EV3REPORT.TXT)"
grep -q '^===== dmesg' /media/bootfs/EV3REPORT.TXT; result $? "the report is complete" "$(tail -n 5 /media/bootfs/EV3REPORT.TXT)"
finish
