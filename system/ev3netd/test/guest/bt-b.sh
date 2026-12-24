. /nettest/lib.sh
# The other device: looks for the brick and connects to it.
hciattach /dev/ttyAMA2 &
echo bluetooth_name=Pocitac > /etc/ev3net.conf
boot
wait_for 30 "Bluetooth is on" is bt.state on
address=
for i in 1 2 3 4; do
	ev3net bt scan > /tmp/scan
	address=$(awk -F'\t' '$2 == "Kostka" { print $1 }' /tmp/scan)
	[ -n "$address" ] && break
done
[ -n "$address" ]; result $? "scan finds the brick" "$(cat /tmp/scan)"
out=$(ev3net bt pair "$address" 2>&1); [ "$out" = "the other device ended the pairing" ]; result $? "refused pairing is reported" "$out"
ev3net bt pair "$address"; result $? "pairing" failed
ev3net bt list | grep -q "^$address	Kostka	1	.*	1\$"; result $? "paired, offers a network" "$(ev3net bt list)"
link_start; killall ev3link # only the program that is sent
plain=$(echo "$address" | tr -d : | tr A-F a-f)
check_link "a program over Bluetooth without a network" "bluetooth=$plain"
head -c 200000 /dev/urandom > /tmp/blob; s=$(date +%s)
ev3 "bluetooth=$plain" push /tmp/blob blob 2>&1 && ev3 "bluetooth=$plain" get blob /tmp/back 2>/dev/null; cmp /tmp/blob /tmp/back; result $? "200 kB there and back over Bluetooth" "$(cat /tmp/ev3home/daemon.log)"
echo "      $(($(date +%s) - s)) s"
ev3 "bluetooth=$plain" quit
wait_for 20 "the service is free again" is bt.state on
ev3net bt connect "$address" serial; result $? "connect the serial port" failed
wait_for 5 "serial port is open" test -e /run/ev3/serial
(sleep 2; echo ahoj > /run/ev3/serial) & timeout 8 head -n 1 /run/ev3/serial > /tmp/answer
grep -q 'odpoved ahoj' /tmp/answer; result $? "data in both directions" "$(cat /tmp/answer)"
ev3net bt disconnect "$address"; wait_for 8 "serial port is closed" test ! -e /run/ev3/serial
wait_for 8 "free" is bt.state on
ev3net bt connect "$address"; result $? "connect to the network" failed
wait_for 15 "address from the brick" sh -c "ev3net status | grep -q 'bt.ip	10.0.1'"
ping -c 3 -W 3 10.0.1.1 >/dev/null 2>&1; result $? "ping over Bluetooth" "no answer"
is bt.state connected; result $? "state" "$(field bt.state)"
ev3net bt disconnect "$address"; wait_for 8 "disconnected" is bt.state on
ev3net bt forget "$address"; ! ev3net bt list | grep -q "$address	Kostka	1"; result $? "forget" "still paired"
ev3net bt enable 0; wait_for 5 "off" is bt.state off
ev3net bt enable 1; wait_for 25 "on again" is bt.state on
finish
