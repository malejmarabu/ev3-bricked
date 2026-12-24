. /nettest/lib.sh
ap_start

boot
wait_for 10 "the adapter is ready" is wifi.state idle
sleep 2
ev3net wifi scan > /tmp/scan; grep -q '^Doma 5%25	-[0-9]*	1	0	0$' /tmp/scan; result $? "scan" "$(cat /tmp/scan)"
out=$(ev3net wifi connect "Doma 5%" spatneheslo 2>&1); [ $? = 1 ] && [ "$out" = "wrong password" ]; result $? "wrong password is reported" "$out"
! grep -q network= /etc/wpa_supplicant.conf; result $? "a network that failed is not saved" saved
out=$(ev3net wifi connect "Neni" spatneheslo 2>&1); [ "$out" = "the network did not answer" ]; result $? "missing network" "$out"
ev3net wifi connect "Doma 5%" tajneheslo; result $? "connect" failed
is wifi.state connected && field wifi.ip | grep -q ^192.168.7.2; result $? "address" "$(field wifi.ip)"
link_start; sleep 2
# The access point stands for a stranger in the network: he comes in through wlan0.
ip=$(field wifi.ip)
grep -q 'br0:' /proc/net/dev; result $? "the bridge exists" "$(cat /proc/net/dev)"
echo "      listening: $(netstat -ltn | awk '/:301/ {print $4}' | tr '\n' ' ')"
! (sleep 1 | nc -w 2 "$ip" 3018 | grep -q EV3LINK); result $? "the port without a key is closed in Wi-Fi" "open"
(sleep 1) | nc -w 2 "$ip" 3017 | grep -q '^EV3LINK 1 .* 0$'; result $? "the port with a key is open" "closed"
ev3net wifi scan | grep -q '^Doma 5%25	-[0-9]*	1	1	1$'; result $? "scan shows the connection" "$(ev3net wifi scan)"
ev3net wifi connect "Doma 5%" tajneheslo; result $? "connect once more" failed
out=$(ev3net wifi connect "Doma 5%" spatneheslo 2>&1); [ "$out" = "wrong password" ]; result $? "wrong password for a saved network" "$out"
grep -q tajneheslo /etc/wpa_supplicant.conf; result $? "the old password stays" "$(cat /etc/wpa_supplicant.conf)"
wait_for 20 "back with the old password" sh -c "ev3net status | grep -q 'wifi.ip	192.168.7.2'"
ev3net ip static 192.168.7.99 255.255.255.0 192.168.7.254 1.1.1.1; result $? "static address" failed
wait_for 4 "static address is used" is wifi.ip 192.168.7.99
wait_for 4 "static route" is net.gateway 192.168.7.254
wait_for 4 "static DNS" grep -q 1.1.1.1 /etc/resolv.conf
ev3net ip static 300.1.1.1 255.255.255.0 2>/dev/null; [ $? = 1 ]; result $? "bad address is refused" accepted
ev3net ip dhcp; wait_for 8 "back to DHCP" sh -c "ev3net status | grep -q 'wifi.ip	192.168.7.2'"

kill $netd; wait $netd; sleep 1; killall wpa_supplicant udhcpc 2>/dev/null; ifconfig wlan0 0.0.0.0 down
ev3netd 2>>/run/ev3/netd.log & netd=$!
wait_for 20 "connects by itself after a restart" sh -c "ev3net status | grep -q 'wifi.ip	192.168.7.2'"
ev3net wifi enable 0; is wifi.state off; result $? "off" "$(field wifi.state)"
ev3net wifi enable 1; wait_for 20 "on again" is wifi.state connected
ap "Kavarna" ""
wait_for 10 "the connection is lost" is wifi.state idle
ev3net wifi connect Kavarna ""; result $? "open network" failed
ev3net wifi forget "Doma 5%"; ! grep -q 446f6d61 /etc/wpa_supplicant.conf && ! grep -q Doma /etc/wpa_supplicant.conf; result $? "forget" "still saved"
finish
